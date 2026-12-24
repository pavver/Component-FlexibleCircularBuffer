# test

Host tests: built with sanitizers by the Makefile, against a stand-in for FreeRTOS.

- `freertos/` - the FreeRTOS calls the buffer uses, over a host mutex
- `tests.cpp` - the tests: each method, a random run against a plain list, threads, the snapshot
