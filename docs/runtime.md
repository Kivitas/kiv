# Runtime and bytecode

The Rust frontend tokenizes and parses UTF-8 source, resolves lexical
bindings and function calls, and emits bytecode. The CLI calls `kiv_compile` and releases
frontend buffers using `kiv_bytes_free`. The frontend exports its package
version through `kiv_version`. The C ABI lives in
[`include/kiv/frontend.h`](../include/kiv/frontend.h).

## Bytecode

Bytecode is an internal, in-memory format. Opcode numbers are defined in
[`include/kiv/opcodes.h`](../include/kiv/opcodes.h). A Rust unit test
checks that the frontend and C++ values match.

- Integer literals use an eight-byte little-endian signed immediate.
  Strings use a four-byte little-endian length followed by UTF-8 bytes.
- Binary operators consume two operand-stack values and push the result.
  Negation replaces one value. `PRINT` consumes one value.
- Local slots are zero-indexed. A declaration consumes the initializer
  from the operand stack and appends a slot. Loading copies a slot onto
  the operand stack. Storing consumes the top operand and replaces a slot.
  Slots are relative to the current call frame. Leaving a scope truncates the
  slots to the enclosing scope's size.
- Jumps encode four-byte little-endian absolute offsets in the current
  chunk. A conditional jump consumes an integer and branches when it is
  zero. The frontend targets instruction boundaries. The script body ends
  with `HALT`. Function bodies follow it in declaration order.
- `FUNCTION` marks an entry with a four-byte arity. `CALL` encodes a four-byte
  absolute entry offset and four-byte arity. It consumes the arguments and
  initializes the callee's local slots. `RETURN` leaves the result on the
  caller's operand stack. `POP` discards a result when a call is a statement.

`kiv --disassemble script.kiv` lists all instructions with decimal byte
offsets. Jump and call offsets refer to the positions in that listing.
The listing quotes strings and represents bytes outside printable ASCII as
`\xNN`.

## Call frames

The VM uses one operand vector and one local vector. A call frame tracks its
return offset and the beginning of its operands and locals. On return, the VM
restores the caller's frame, drops the callee's locals, and keeps the result
above the caller's saved operands. Recursion advances an explicit frame stack
instead of nesting C++ calls.

## Garbage collection

Strings are the only managed objects and contain no references to other
managed objects. The non-moving collector marks strings reachable from
the operand stack and live local slots, including values held by suspended
callers, then frees unmarked objects.
Collection can run before an allocation. During concatenation both
operands remain rooted until the result exists.

## Native execution

Linux/x86-64 builds can translate standalone integer print expressions
made from integer literals, arithmetic, negation, and comparisons. The VM
starts compilation only when the active frame has no pending operands. Local
values, strings, calls, and control flow execute in the interpreter. Regions that exceed
the JIT's bytecode or native stack limits also use the interpreter.

Native code maps start writable and become read-only and executable
before use. If executable pages cannot be installed, the VM interprets
the expression. The cache is scoped to a bytecode chunk and released
before the next chunk runs. A loop can reuse native code for a supported
constant print expression in its body.
