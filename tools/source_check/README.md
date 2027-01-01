# Finding the source of a function again

The C found so far is not kept here (it comes from the game): it lives in a private folder, `src/` next to these tools. `mutate.py` puts one
mistake at a time in functions already found and counts those that check.py sees. Needs `pip install unicorn`, clang and lld.

Tools (run from this folder): `python3 ds.py NAME...` shows the game's machine code with names,
argument registers read by each callee, strings; `python3 check.py src/NAME.c` compiles the C and compares it with the game in
hundreds of random worlds (`-n 1000` for more). A function is found when check.py says OK.

One file per function: `src/NAME.c`, beginning with `#include "game.h"` (types u8..s64, REG16(addr), AT(type, ptr, offset)).
Helpers of other files are declared `extern`. Any `data_XXXXXXXX` or `..._XXXXXXXX` name resolves to its address.

What we want is *source*, as a person would have written it: if/for/while/switch, structs with fields (unknown fields: `u8 pad10[0x20]`),
`switch` for jump tables, constants in hex or named, a short comment on what it does when you can tell from strings, callees or shape. Not a
line-by-line copy of the registers: no goto, no variables named r4, no inline assembler. Don't guess names wildly: keep func_XXXX for callees.

Things to know about the original compiler (CodeWarrior for ARM9):
- `mov r1, r1, lsl #16; mov r1, r1, lsr #16` = (u16) cast; `asr #16` = (s16); `and #0xff` = (u8).
- Narrow parameters: declare them `int` and cast inside (`(u8)x`), since the game's callers don't always clean the upper bits. Same for
  results: return `int` when in doubt. Prototypes of callees: use int / pointers for all arguments.
- `add r0, r0, #0x1b000; str r1, [r0, #0x140]` = one field at 0x1b140.
- `mvn r0, #0` = -1. `bl _s32_div_f` = / (r0) and % (r1), signed; `_u32_div_f` unsigned; the 0x020213f8-0x02023dd4 functions are float and double
  helpers: write `a + b`, `(float)x`... `smull ... lsr #12, orr lsl #20` = (fx32)(((s64)a * b) >> 12), with `adds #0x800; adc #0` = + 0x800 before the shift.
- The magic multiplications (`smull` by 0x66666667 and so on) are divisions by constants: write the division.
- Reads and writes of 0x04xxxxxx are hardware registers: REG16/REG32, in the same order. `ldrh r1,[0x4000208]` whose value is not used:
  `(void)REG16(0x4000208);` (OS_RestoreInterrupts-like code).
- `ldr ip, =f; bx ip`: a last call `return f(...)`. A virtual call: load the vtable, load an entry, blx.
- The function re-reads a field from memory after a call or a write: write the field again rather than keep a local.
- A function whose r0 is still a pointer at the end (constructors, destructors `return this`) returns it if "a caller reads r0: True/None" and r0 was set on purpose.
- __sinit_ functions: static constructors; write the calls and stores plainly.
Notes that check.py may ask for (one per line in the C, exactly):
`// @args f N` f takes a variable number of arguments, N here. `// @icall N`  calls through pointers take N arguments. `// @in f ARG BYTES` / `// @out f ARG BYTES`: argument ARG (0-based) of f points to a local that f
reads / fills (use `*` as f for a call through a pointer). Put the real size of the local.
`// @ret f LO HI` / `// @ret f below N`: f only answers from LO to HI, or from 0 to its argument N not included (a count, a dice); say why beside it.
`// @unset ADDR r6` / `// @unset ADDR sp+16 8` (for in_game.py only): the game reads this value before setting it.
Be honest with these notes: too small a size or N hides mistakes. One real case: a local noted as one point of 8 bytes was the two
posts of a goal, 16 bytes. check.py said OK, a whole match did not.
When check.py says that a `void` function only reached through pointers ends with another r0, look at who calls it: it may return something.

## In the real game

`in_game.py` builds the game with every function found, beside the original code, and plays the same recorded keys with each
(`build`, `record`, `compare`, `find`; its first lines say how). `compare` looks at a picture out of 20, all the sound and the save.
`find` names the function that makes the first difference. check.py comes first, this comes last: both have seen mistakes that the
other had not.

If the function is not C (hand-written assembler: mrc/mcr/msr/swi, protection code that computes its own address, thumb BIOS calls), write nothing and list it
as "asm". If after 6 tries it still differs, list it as "failed" with a line on why. Never change check.py, ds.py, game.h or another function's file.
