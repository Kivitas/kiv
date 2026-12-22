# Language reference

Kiv scripts are UTF-8. A `#` outside a string starts a comment that runs to the
end of the line.

## Statements and scope

| Statement | Effect |
| --- | --- |
| `print expression;` | Write one value followed by a newline. |
| `let name = expression;` | Declare a mutable variable in the current scope. |
| `name = expression;` | Assign to an existing variable. |
| `{ statements }` | Execute statements in a nested scope. |
| `if condition { statements } else { statements }` | Execute the first block when the condition is nonzero. The optional `else` block runs when it is zero. |
| `while condition { statements }` | Reevaluate the condition before each iteration. Execute the body while the condition is nonzero. |

Variable names start with an alphabetic character or underscore and can then
contain alphanumeric characters and underscores. Names are case-sensitive.
`print`, `let`, `if`, `else`, and `while` are reserved.

A name becomes visible after its initializer. Inner blocks may shadow outer
bindings. A second declaration of the same name in one scope is a compile
error. Assignment updates the nearest visible declaration. Variables declared
inside a block leave scope at its closing brace.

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

Parentheses group expressions. Binary operators at the same precedence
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
