Just enough of the C library's interface to build Snake for QNX 6.5 (NBT Evo) without the licensed QNX SDK.
Written from the public API; the numeric values were checked against programs that run on the head unit.
The real functions are the car's own libc.so.3: nothing here ends up in the program except these declarations.
