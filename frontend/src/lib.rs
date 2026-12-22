// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Frontend for kiv: source text in, bytecode out.
//!
//! Pipeline: `lexer::tokenize` -> `parser::parse` -> `compiler::compile`.
//! The C++ runtime reaches it through the `kiv_compile` C ABI.

pub mod compiler;
pub mod lexer;
pub mod opcodes;
pub mod parser;

use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;
use std::slice;

/// Compiles source text to bytecode. Errors are formatted as "line:col: message".
pub fn compile_source(src: &str) -> Result<Vec<u8>, String> {
    let tokens = lexer::tokenize(src).map_err(|e| e.to_string())?;
    let program = parser::parse(&tokens).map_err(|e| e.to_string())?;
    compiler::compile(&program)
}

/// Returns the frontend package version as a process-lifetime C string.
#[no_mangle]
pub extern "C" fn kiv_version() -> *const std::os::raw::c_char {
    concat!(env!("CARGO_PKG_VERSION"), "\0").as_ptr().cast()
}

/// Buffer handed across the C ABI. Allocated here, released by `kiv_bytes_free`.
#[repr(C)]
pub struct KivBytes {
    pub data: *mut u8,
    pub len: usize,
}

impl KivBytes {
    const EMPTY: KivBytes = KivBytes {
        data: ptr::null_mut(),
        len: 0,
    };

    fn from_vec(v: Vec<u8>) -> KivBytes {
        let boxed = v.into_boxed_slice();
        let len = boxed.len();
        KivBytes {
            data: Box::into_raw(boxed) as *mut u8,
            len,
        }
    }
}

/// Compiles UTF-8 source to bytecode across the C ABI.
///
/// # Safety
/// `src` must be readable for `src_len` bytes (or may be null when `src_len` is 0),
/// and `code` and `err` must be valid for writes.
#[no_mangle]
pub unsafe extern "C" fn kiv_compile(
    src: *const u8,
    src_len: usize,
    code: *mut KivBytes,
    err: *mut KivBytes,
) -> i32 {
    if code.is_null() || err.is_null() || (src.is_null() && src_len != 0) {
        return 2;
    }
    *code = KivBytes::EMPTY;
    *err = KivBytes::EMPTY;

    let source: &[u8] = if src_len == 0 {
        &[]
    } else {
        slice::from_raw_parts(src, src_len)
    };

    // A panic must never unwind into C++.
    let result = catch_unwind(AssertUnwindSafe(|| match std::str::from_utf8(source) {
        Ok(text) => compile_source(text),
        Err(_) => Err("source is not valid UTF-8".to_string()),
    }));

    match result {
        Ok(Ok(bytes)) => {
            *code = KivBytes::from_vec(bytes);
            0
        }
        Ok(Err(msg)) => {
            *err = KivBytes::from_vec(msg.into_bytes());
            1
        }
        Err(_) => {
            *err = KivBytes::from_vec(b"internal compiler error".to_vec());
            1
        }
    }
}

/// Frees a buffer produced by `kiv_compile`.
///
/// # Safety
/// `buf` must be null or point to a `KivBytes` written by `kiv_compile`.
#[no_mangle]
pub unsafe extern "C" fn kiv_bytes_free(buf: *mut KivBytes) {
    if buf.is_null() {
        return;
    }
    let b = &mut *buf;
    if !b.data.is_null() {
        drop(Box::from_raw(ptr::slice_from_raw_parts_mut(b.data, b.len)));
    }
    *b = KivBytes::EMPTY;
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::opcodes::*;

    #[test]
    fn precedence_and_bytecode_layout() {
        let code = compile_source("print 1 + 2 * 3;").unwrap();
        let mut expected = vec![OP_PUSH_INT];
        expected.extend(1i64.to_le_bytes());
        expected.push(OP_PUSH_INT);
        expected.extend(2i64.to_le_bytes());
        expected.push(OP_PUSH_INT);
        expected.extend(3i64.to_le_bytes());
        expected.push(OP_MUL);
        expected.push(OP_ADD);
        expected.push(OP_PRINT);
        expected.push(OP_HALT);
        assert_eq!(code, expected);
    }

    #[test]
    fn string_literal_is_length_prefixed() {
        let code = compile_source("print \"hi\";").unwrap();
        let mut expected = vec![OP_PUSH_STR];
        expected.extend(2u32.to_le_bytes());
        expected.extend(b"hi");
        expected.push(OP_PRINT);
        expected.push(OP_HALT);
        assert_eq!(code, expected);
    }

    #[test]
    fn comments_and_empty_program() {
        assert_eq!(compile_source("# nothing here\n").unwrap(), vec![OP_HALT]);
    }

    #[test]
    fn syntax_error_reports_position() {
        let err = compile_source("print 1 +;").unwrap_err();
        assert_eq!(err, "1:10: expected an expression");
    }

    #[test]
    fn unknown_character_reports_position() {
        let err = compile_source("print 1 $ 2;").unwrap_err();
        assert_eq!(err, "1:9: unexpected character '$'");
    }

    #[test]
    fn names_must_be_in_scope() {
        let err = compile_source("{ let x = 1; }\nprint x;").unwrap_err();
        assert_eq!(err, "2:7: undefined variable 'x'");

        let err = compile_source("let x = x;").unwrap_err();
        assert_eq!(err, "1:9: undefined variable 'x'");

        let err = compile_source("let x = 1;\nlet x = 2;").unwrap_err();
        assert_eq!(err, "2:5: duplicate declaration of 'x'");

        let err = compile_source("x = 1;").unwrap_err();
        assert_eq!(err, "1:1: undefined variable 'x'");
    }

    #[test]
    fn call_targets_point_to_function_headers() {
        let code = compile_source("print id(7,); fn id(x,) { return x; }").unwrap();
        let mut expected = vec![OP_PUSH_INT];
        expected.extend(7i64.to_le_bytes());
        expected.push(OP_CALL);
        expected.extend(20u32.to_le_bytes());
        expected.extend(1u32.to_le_bytes());
        expected.extend([OP_PRINT, OP_HALT, OP_FUNCTION]);
        expected.extend(1u32.to_le_bytes());
        expected.push(OP_LOAD_LOCAL);
        expected.extend(0u32.to_le_bytes());
        expected.extend([OP_RETURN, OP_PUSH_INT]);
        expected.extend(0i64.to_le_bytes());
        expected.push(OP_RETURN);
        assert_eq!(code, expected);
    }

    #[test]
    fn functions_have_separate_scopes_and_checked_call_sites() {
        for (source, message) in [
            ("fn f() {}\nfn f() {}", "2:4: duplicate function 'f'"),
            ("fn f(x, x) {}", "1:9: duplicate parameter 'x'"),
            (
                "fn f(x) { let x = 0; }",
                "1:15: duplicate declaration of 'x'",
            ),
            ("print f();", "1:7: undefined function 'f'"),
            (
                "fn f(x) {}\nf();",
                "2:1: function 'f' expects 1 argument(s), got 0",
            ),
            (
                "let x = 1;\nfn f() { return x; }",
                "2:17: undefined variable 'x'",
            ),
            (
                "{ fn f() {} }",
                "1:3: functions must be declared at top level",
            ),
        ] {
            assert_eq!(compile_source(source).unwrap_err(), message, "{source}");
        }
        assert!(compile_source("f(); fn f() { let f = 0; { let f = f + 1; } }").is_ok());
    }

    #[test]
    fn transfer_statements_require_their_enclosing_context() {
        for (source, message) in [
            ("{ return; }", "1:3: 'return' outside a function"),
            ("if 1 { break; }", "1:8: 'break' outside a loop"),
            ("fn f() { continue; }", "1:10: 'continue' outside a loop"),
        ] {
            assert_eq!(compile_source(source).unwrap_err(), message, "{source}");
        }
    }

    #[test]
    fn deeply_nested_syntax_is_a_compile_error() {
        let source = format!("print {}1{};", "(".repeat(200), ")".repeat(200));
        assert!(compile_source(&source)
            .unwrap_err()
            .contains("syntax nesting limit exceeded"));
    }

    #[test]
    fn a_long_expression_chain_compiles() {
        let source = format!("print 0{};", " + 1".repeat(20_000));
        assert!(compile_source(&source).is_ok());
    }

    #[test]
    fn integer_overflow_is_a_lex_error() {
        let err = compile_source("print 9223372036854775808;").unwrap_err();
        assert_eq!(err, "1:7: integer literal out of range");
    }
}
