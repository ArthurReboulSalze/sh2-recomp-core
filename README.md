# SH-2 recompilation core

Current licensing and the grant for existing owner contributions are documented in [LICENSE-SCOPE.md](LICENSE-SCOPE.md).

A platform-neutral C11 core for static SH-2 recompilation. It implements
power-on vector reads and a first instruction subset covering integer and
control operations, selected memory transfers and delayed branches. Board
consumers supply the bus, firmware and timeline. Each processor has its own
state and callbacks.

The `sh2-aot` tool emits C operation functions from a big-endian image.
The same provider also exposes the native-function graph and generation API
through `sh2_recomp/function.h`, `sh2_recomp/function_graph.h` and
`sh2-function-aot`. Both generation paths share instruction semantics,
retirement, guarded memory operations and the SH7604 peripheral models.
Board adapters keep ownership of their bus, clock domains and interrupt sources.

`sh2-function-aot` accepts `-` for its output destination to write generated C
to stdout. A build driver can create its own new output file exclusively and
pass that stream, without depending on the host C runtime's `fopen` x mode.
Diagnostics remain on stderr. This changes output ownership only, not emitted
code or the runtime API; existing file-output callers need no change.

Some programs rewrite an instruction while they run: a routine that is
returned from at once or not, or a branch with either condition. Each such
word is declared with every value it may hold, `<address> <mask> <value>...`
per line in `--live-words=<file>`, all hexadecimal. The mask is `ffff` for the
word or `ff00` or `00ff` for one of its bytes. The function that contains the
word reads it from mapped guest memory each time it runs and executes the
value that is there. Every value must have a native instruction, also in a
delay slot; generation fails otherwise. `Sh2FunctionCode` lists the words. Their
changing bits are left out of `code_hash`, and `sh2_function_live_valid` says
whether they hold declared values. An undeclared value runs nothing: the
function returns `SH2_FUNCTION_UNIMPLEMENTED` before it.

A generated function hands over to its caller only at safepoints. They follow from
the program alone: one lies where a call arrives, and one at the target of a branch
or jump that does not go forward. Which addresses are entries, and how a program is
divided into images, changes no safepoint and no clock count. An interpreter that
shares a program with generated code keeps to the same ones with
`sh2_function_goes_on`, and finds the wait loops and byte copies that generated code
takes as a whole in `sh2_recomp/function_patterns.h`.

Strict execution checks the current fetch word at the guest PC before
calling a generated function. The separately linked interpreter shares the
instruction semantics and can continue after a catalog miss. Decode misses,
bus waits and faults are explicit results. Instruction coverage remains the
implemented subset; unsupported operations are reported explicitly rather
than silently changing the consumer's execution policy.

The optional SH7604 bus controller models the keyed control registers,
refresh counter, compare flag and mode-register write window. Board bindings
advance it with SH-2 clock counts, consume refresh requests and apply memory
effects. The component uses the register layout from section 7 of the
[Hitachi SH7604 Hardware Manual](https://antime.kapsi.fi/sega/files/sh7604.pdf).

`Sh7604System` handles the standby and cache control registers. The caller
owns peripheral clock gating, cache storage, and the purge of valid entries
and replacement state. The register layout and reset values follow sections
8.2.1 and 14.2.1 of the [Renesas SH7604 Hardware Manual](https://www.renesas.com/ja/document/mah/superh-risc-engine-sh7604).

`Sh7604Cache` supplies write-through caching for ordinary memory spans. It
uses the processor's 16-byte lines, pseudo-LRU replacement and read-fill
controls. Consumers supply the live backing bytes and choose cacheable or
cache-through addressing.

## Build

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --timeout 0
```

Consumers can use `add_subdirectory` and link `sh2-recomp-core::core` for
strict execution or `sh2-recomp-core::interpreter` for fallback.
Run `sh2-aot input.bin catalog.c name [base]` with the host-built generator.
The caller provides the guest addresses and links the emitted
`sh2_catalog_name` from the generated source. Keep generated catalogs
derived from owned guest inputs in the consumer's private build directory.

The fixtures exercise power-on reset, delayed call and return, a retried
store, signed loads, native and interpreter parity, and fallback on a
changed fetch word. Instruction encodings and operands follow the
[Renesas SH-1/SH-2/SH-DSP Software Manual](https://www.renesas.com/en/document/mas/sh-1sh-2sh-dsp-software-manual?r=1054686).
See [LICENSE](LICENSE) for the project license.

## Used by

No public repository pins this core yet.

---

<p align="center">
  <sub><b>R.A.I.D. — Retro AI Development</b> · a Discord for AI-assisted retro reverse-engineering, decomp &amp; recomp</sub>
</p>

<p align="center">
  <a href="https://discord.gg/Ad9BwSzctP"><img src=".github/raid-discord.png" alt="Join the Retro AI Development (R.A.I.D.) Discord" width="200"></a>
</p>
