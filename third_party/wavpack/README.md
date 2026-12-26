# WavPack decoder

Decoder sources from [WavPack 5.9.0](https://github.com/dbry/WavPack/tree/5803634a030e2a11dba602ba057b89cc34486c67).
See [COPYING](COPYING) for the BSD license. This subset includes the unpacking
and stream reader dependencies for memory-backed mono streams. Encoder,
tools, assembly optimizations and file I/O frontends are omitted.
The local header includes intrin.h for MinGW as well as MSVC.
