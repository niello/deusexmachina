# HRD format

HRD (human-readable data) is the text format for game data, configs and other files edited by hand. It has roughly the same data model as JSON, with less punctuation, comments, two kinds of strings and typed vectors.

> This grammar is implemented by `DEM::HRD::CReader` in `Data/HRD`. The old `CHRDParser`, which still loads all the data, doesn't support all of it.

```
// An item template
Item
{
    Name = "Rapier"
    ClassID = 'Weapon'
    Weight = 1.5
    Tags = ['Equipment', 'Piercing']
    Offset = (0.0, 1.2, -0.3)
    Owner = null

    OnEquipped = <<
        print("It's " .. Item.Name)
    >>
}
```

## File

A file is a list of `key = value` pairs, like an object without the outer braces. An empty file is valid.

The text is UTF-8, with or without a BOM. Invalid UTF-8 is an error.

## Types

The type of a value is defined by its text alone. The parser reports it, and the code that uses the parser decides what to make of it. For example, the engine usually loads `'text'` as `CStrID` and `(1.0, 2.0, 3.0)` as `vector3`, but the format itself knows nothing about these classes.

| Type | Example |
|---|---|
| Null | `null` |
| Bool | `true`, `false` |
| Integer | `5`, `-12`, `0xFF` |
| Non-integer | `0.5`, `1e-3`, `inf` |
| Double-quoted string | `"text"`, `<<text>>` |
| Single-quoted string | `'text'` |
| Object | `{ A = 1 B = 2 }` |
| Array, values of any types | `[1, 'a', null]` |
| Vector, simple values of the same type | `(1, 2, 3)` |

`null`, `true`, `false`, `inf` and `nan` are lowercase only.

## Separators

Pairs and values can be separated by whitespace, a comma, or both. A comma after the last one is fine. Two commas in a row and a comma before the first one are errors.

```
A = 1 B = 2, C = [1 2, 3,]
```

Whitespace is a space, a tab or a line break. Outside of strings it has no other meaning, and line breaks are not special.

A separator is required only where two unquoted keys, numbers or keywords would otherwise merge into one. `A=5B=3` is an error because `5B` is not a number, but `A{B=1}C=2` and `['a''b']` are valid.

## Keys

A key is always a string. It can be written in quotes or without them:

```
Name = 1
"Name with spaces" = 2
'Name' = 3
10 = 4
Data:items/sword-01.hrd = 5
```

An unquoted key may contain letters, digits, `_ - + . : /` and any non-ASCII characters. All other characters need quotes. An unquoted key is the same as a double-quoted one, even if it looks like a number or a keyword.

`=` between a key and its value is optional. It is normally omitted before `{` and `[`:

```
Children
{
    Sword { Damage = 5 }
}
```

The parser passes all pairs on in the file order. Repeated keys are not an error for it, their meaning is up to the code that uses the parser.

## Numbers

An integer is decimal or hexadecimal. Hexadecimal ones start with `0x`. The valid range is from -2^63 to 2^64-1, anything outside of it is an error.

A number with a dot or an exponent is a non-integer, so `5` and `5.0` have different types. `inf` and `nan` are non-integers too. Digits may be omitted on one side of the dot: `.3` and `3.` are valid.

Any number may start with `+` or `-`.

These are errors: `007`, `-`, `.`, `1e`, `5B`.

## Strings

Single-quoted and double-quoted strings differ only in type. Both follow the same rules, and either can contain the other's quotes as is.

A string may span multiple lines. Line breaks become part of the text exactly as they are in the file.

| Escape | Meaning |
|---|---|
| `\n` `\t` `\r` | Line feed, tab, carriage return |
| `\\` `\"` `\'` | The character itself |
| `\` at the end of a line | The line break and the indentation of the next line are skipped |

Any other escape is an error.

The last one is for wrapping a long text in the file without breaking it in the value:

```
Text = "This is a long text that is \
        a single line in the game."
```

Adjacent strings are not joined: `['a' 'b']` has two elements.

### Raw strings

Everything between `<<` and `>>` is taken as is, including quotes, backslashes and line breaks. This is good for scripts and markup. The result is a normal double-quoted string.

```
Code = <<print("It's a \d+ pattern")>>
Link = <<<a href="x">text</a>>>
```

The text starts right after the first `<<`, even if the next character is `<` again. If there are more than two `>` in a row, the last two close the string, so the value of `Link` above is `<a href="x">text</a>`. The text can't contain `>>` in any other place. Use a quoted string for that, it can hold any text.

## Vectors

All values in `()` must have the same type, which can be bool, integer, non-integer or one of the two string types. The only exception is a mix of integers and non-integers, which makes the whole vector non-integer: `(128, 43.5, 115)`.

A vector can have any number of elements. An empty one is valid and has no element type.

A vector can't contain `null`, objects, arrays or other vectors. Use an array for them: `[(1, 2), (3, 4)]`.

## Comments

`// ...` lasts until the end of the line, `/* ... */` can span multiple lines. A comment works as whitespace. Inside a string it is just text.

Unlike in C++, block comments nest, so code that already has them can be commented out as a whole:

```
/*
A = 1 /* old value */
B = 2
*/
```

Every `/*` inside a block comment needs its own `*/`, even if it is in a string or after `//`. An unclosed comment is an error. Nesting can be turned off by building the parser with `DEM_HRD_NESTED_COMMENTS=0`.

`\` at the end of a line doesn't continue a `//` comment.

## Grammar

`{ }` is zero or more, `[ ]` is optional, `|` is a choice. Whitespace and comments are omitted.

```
file     = [ pairs ]
pairs    = pair { [ "," ] pair } [ "," ]
pair     = key [ "=" ] value
key      = word | string

value    = "null" | "true" | "false" | number | string | object | array | vector
values   = value { [ "," ] value } [ "," ]
object   = "{" [ pairs ] "}"
array    = "[" [ values ] "]"
vector   = "(" [ simple { [ "," ] simple } [ "," ] ] ")"
simple   = "true" | "false" | number | string

number   = [ "+" | "-" ] ( integer | real | "inf" | "nan" )
integer  = decimal | "0x" hexdigit { hexdigit }
decimal  = "0" | digit1to9 { digit }
real     = decimal "." { digit } [ exponent ]
         | "." digit { digit } [ exponent ]
         | decimal exponent
exponent = ( "e" | "E" ) [ "+" | "-" ] digit { digit }

string   = '"' { char | escape } '"'
         | "'" { char | escape } "'"
         | "<<" { char } ">>"
word     = wordchar { wordchar }
wordchar = letter | digit | "_" | "-" | "+" | "." | ":" | "/" | nonascii
```
