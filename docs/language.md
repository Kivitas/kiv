# Language reference

Kiv scripts are UTF-8. A `#` outside a string starts a comment that runs to the
end of the line. Statements that perform an action end with a semicolon.
Blocks are delimited by braces.

## Statements and scope

| Statement | Effect |
| --- | --- |
| `print expression;` | Write one value followed by a newline. |
| `let name = expression;` | Declare a mutable variable in the current scope. |
| `name = expression;` | Assign to an existing variable. |
| `{ statements }` | Execute statements in a nested scope. |
| `if condition { statements } else { statements }` | Execute the first block when the condition is nonzero. If the condition is zero, run the optional `else` block. |
| `while condition { statements }` | Reevaluate the condition before each iteration. Execute the body while the condition is nonzero. |
| `break;` | Leave the nearest enclosing loop. |
| `continue;` | Reevaluate the condition of the nearest enclosing loop. |
| `name(arguments);` | Call a function and discard its result. |
| `return expression;`, `return;` | Return from a function. A bare return yields `0`. |

Variable names start with an alphabetic character or underscore and can then
contain alphanumeric characters and underscores. Names are case-sensitive.
`print`, `let`, `if`, `else`, `while`, `fn`, `return`, `break`, and
`continue` are reserved. Scripts upgrading from 0.1 need to rename any variables
called `fn`, `return`, `break`, or `continue`.

A name becomes visible after its initializer. Inner blocks may shadow outer
bindings. A second declaration of the same name in one scope is a compile
error. Assignment updates the nearest visible declaration. Variables declared
inside a block leave scope at its closing brace.

`break` and `continue` are valid inside a loop body. Both discard the locals
of the scopes they leave. A nested loop handles its own exits.

## Functions

Declare named functions at script level with
`fn name(parameter, ...) { statements }`. Declarations are visible throughout
the script, including to earlier calls and other functions. Names are resolved
at compile time. Function names are separate from local variable names, so a
call always resolves to a function declaration.

Parameters are mutable locals in the function body's scope. Each invocation has
its own parameters and locals. A function can call other declared functions and
access its own bindings. It has no access to variables declared by the script
or by its caller. Duplicate function names and duplicate parameters are compile
errors.

Calls take exactly the declared number of arguments. Arguments evaluate once
from left to right. Calls can appear inside expressions, including as
arguments to other calls. Parameter and argument lists support an optional
trailing comma.

`return expression;` evaluates the expression and exits the current call.
Both a bare `return;` and reaching the end of a function yield the integer
`0`. Returning from script level is a compile error. Recursion is available,
with a runtime limit of 1,024 active function calls.

```kiv
print greet("Kiv");  # Hello, Kiv!

fn greet(name) {
    return "Hello, " + name + "!";
}
```

## Values and operators

Kiv has signed 64-bit integers and strings. Decimal integer literals range
from `0` to `9223372036854775807`. Write the most negative integer as
`-9223372036854775807 - 1`. Double quotes delimit strings. String contents
are taken literally, including backslashes and newlines.

| Precedence, highest first | Operator | Behavior |
| --- | --- | --- |
| 1 | Unary `-` | Integer negation. |
| 2 | `*` | Integer multiplication. |
| 3 | `+`, `-` | Integer addition or subtraction. `+` also concatenates two strings. |
| 4 | `<`, `<=`, `>`, `>=` | Signed integer comparison. |
| 5 | `==`, `!=` | Compare integers by value and strings by their contents. Different value types compare unequal. |

Parentheses group expressions. Function calls are primary expressions and bind
more tightly than unary or binary operators. Binary operators at the same precedence
associate to the left. Integer arithmetic wraps on overflow. Comparisons
return `1` for true and `0` for false. Conditions require an integer, with
zero considered false and every other integer considered true. Unsupported
operand types produce a runtime error.

```kiv
let label = "outer";
{
    let label = label + "!";
    print label;           # outer!
}
print label;               # outer
print 20 - 4 - 3;          # 13
print -4 < 0;              # 1
```
