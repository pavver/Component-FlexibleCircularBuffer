# test/freertos

A stand-in for the FreeRTOS headers the buffer includes, for host builds only.

- `FreeRTOS.h` - mutex create, take, give and delete over `std::mutex`
- `semphr.h` - empty: the calls live in FreeRTOS.h
- `task.h` - empty: included by the buffer, nothing used
