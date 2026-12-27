# Win64 exception handling

Build the `xc` target with MSVC x64. Keep `x_win64_personality.lib` beside `xc.exe` when moving the compiler. From a Visual Studio x64 developer shell, compile this example with `xc example.src -o example.exe`. The executable returns 44.

```x
function Fail() returns int { throw FileException(); }
function Main() returns int {
    try { return Fail(); }
    catch (FileException err) { return 44; }
}
```

The native exception path accepts parameterless functions returning `int` or `void`. It supports nested protected blocks, standard exception constructors with no arguments or a plain string literal without escapes, ordered typed handlers, catch-all, rethrow, simple returns and direct parameterless calls in the same module. Reading the catch binding, a nested try inside a handler, general expressions and local owners other than `Unique[int]` are outside this subset. Unsupported native forms report `XN48C002F`.

An unhandled X exception writes its canonical type and optional message to stderr and exits with code 70. The entry filter only handles the pending X exception on the current thread. Numeric traps and foreign exceptions are not converted to X exceptions.

## Local integer owners in xc

```x
function Main() returns int {
    try {
        Unique[int] first = Unique[int].Create(17);
        Unique[int] second = first.Take();
        second.Reset();
        throw InvalidArgument();
    } catch { return 53; }
}
```

Compile with the same command as above. An uninitialized handle starts empty. `Create()` allocates a zero-initialized integer; the one-argument form accepts a nonnegative decimal int literal. A failed allocation raises the emergency `OutOfMemory` exception. `Take()` clears the source, and `Reset()` releases the current resource. Automatic cleanup skips empty slots and runs in reverse declaration order. Use explicit local declarations in parameterless functions outside catch bodies.

## Owned frames with explicit destructor bindings

Use `emit_win64_owned_exception_sections(unit, contracts, symbols)` when the host supplies ownership contracts and external non-throwing destructors. Serialize the result with `write_binary_object` and link it with the host, the Win64 runtime and ntdll. The driver automatically binds the built-in `Unique[int]` contract. Other resources still require the host API.

The entry point can take up to four `take Unique[T]` parameters as resource pointers in the Win64 argument registers. A null pointer denotes an empty owner. The current frame accommodates nine flow variables including parameters and catch bindings. Local declarations such as `Unique[Device] local = first.Take();` transfer the pointer and clear the original slot. Declarations within handlers and calls taking owner arguments from X code are still unsupported.

Each protected scope has a cleanup target ahead of its enclosing handlers. On an X exception it clears live slots in reverse order, calls their destructors, then rethrows the same object outside that scope. Ordinary scope exit and return also clear the slots; return values survive destructor calls. See `tests/win64_owned_emit.cpp` and `tests/win64_owned_run.cpp` for a linked executable example. Run `ctest -C Release -R win64_owned_cleanup --output-on-failure` in the MSVC x64 build directory.

## Separate cleanup objects

`compile_win64_cleanup_pads(unit, contracts, symbols)` emits an AMD64 COFF companion object. The returned pad records identify the source function index, throwing block, destination block, external pad name and ordered owner IDs. The native exception path does not yet call these pads.

Each pad takes a writable array of resource addresses in RCX (indexed by the function's FlowVariableId, with null denoting an empty slot) and the pending exception pointer in RDX. Both arguments are saved outside the outgoing 32-byte shadow space. Cleanup follows the CFG from inner to outer scope. Each non-null slot is cleared before passing its previous address to the resolved destructor in RCX. The current emitter accepts external non-throwing destructor methods and trivial drops. Missing symbols, unsupported calls and invalid contracts reject the whole object.

The final call targets `__x_eh_resume` for a function escape or `__x_eh_dispatch` for a local handler. Both receive the exception pointer, slot array, source function index and destination block ID, in that order. The two indices are module-local 32-bit values. These are provisional, non-returning runtime hooks; a return traps. Each pad has its own Win64 unwind record. The parent frame, handler registration and runtime implementation are separate integration work.

## Registering a Win64 handler

Set `X64CodegenOptions::emit_win64_exception_handler` to register the shared `__x_eh_personality` on compiled functions. Link the Windows target `x_win64_personality` into the program. Direct object producers can instead set `NativeFunctionCodeArtifact::win64_exception_handler` per function and supply a plain version 1 unwind record. The emitter sets EHANDLER and appends an image-relative COFF relocation after the padded code slots. Ordinary builds require no extra library.

For direct PE output, `Pe64FunctionUnwind::exception_handler_text_offset` identifies code already present in the image, relative to the start of the text section. Zero is a valid offset; an absent value leaves the frame unregistered.

After the personality RVA, the COFF emitter writes a zero marker for registration without clauses. For exception functions it writes the DWORD tag `0x31484558`, clause count and four DWORDs per clause: protected start, protected end, standard type ordinal (or `UINT32_MAX` for catch-all), and handler offset. Code offsets are relative to the function start. A saved return address must be greater than the start and at most the end. Inner clauses precede outer clauses, in source order at each level.

The personality checks the pending object and matches descriptors through their parent chain. On a match it transfers control through `RtlUnwindEx`; otherwise the search continues. A handler releases the object when it finishes or replaces it, and preserves it on rethrow. Allocation failure selects a per-thread emergency OutOfMemory object.
