# Flexible Circular Buffer

## Overview

This is a flexible circular buffer implementation that allows storing arrays of variable length. Unlike a traditional circular buffer, it can accommodate arrays of different sizes, such as text strings. When the buffer is full, new arrays overwrite the old ones, similar to a standard circular buffer.

Usage Example

```C++
#include "FlexibleCircularBuffer.h"

// Initialize the buffer with a capacity for 40 characters and a maximum of 5 lines.
static FlexibleCircularBuffer<char> logBuffer = FlexibleCircularBuffer<char>(40, 5);

int main()
{
    // Example of writing lines to the buffer.
    const char* line1 = "its first line.";
    logBuffer.WriteLine(line1, (uint16_t)strlen(line1) + 1);

    const char* line2 = "second line";
    uint32_t id = logBuffer.WriteLine(line2, (uint16_t)strlen(line2) + 1);

    // Example of reading and printing lines from the buffer.
    BufferLine<char>* line = logBuffer.ReadFirst();
    while (line != nullptr)
    {
        std::cout << line->GetData() << "\n";
        line = logBuffer.FreeAndReadNext(line);
    }
}
```

## Methods

Every method locks the buffer (FreeRTOS mutex, see `ThreadSafe`), so one thread can write while another reads.

### `WriteLine`
Writes a line to the buffer. The first argument is the line itself, and the second argument is its length. Returns a unique ID for the line: IDs start at 1 and grow by one per line. Returns 0 if the data is empty or longer than half of the buffer's capacity.

When the line does not fit, or the buffer already holds `maxLines` lines, the oldest lines are dropped to make room.

### `WriteToLastLine`
Appends data to the end of the last line. The first argument is the identifier of the last line, and the second and third are the data and its length. For `char` data, a `'\0'` that ends the line is replaced by the new data, so two strings join into one. Returns the line's ID, or 0 if the data is empty, the ID is not the last line's, or the line would take more than half of the buffer. Older lines are dropped to make room.

### `ReadFirst`
Reads and returns a copy of the first line in the buffer as a `BufferLine<T>`, where T is the data type. If the buffer is empty returns nullptr.

### `ReadNext`
Takes the ID of a line and returns a copy of the next line in the buffer. Returns nullptr if there is no next line. If the line with that ID was already overwritten, it returns the first line, so a reader that fell behind goes on with what is left.

### `ReadLast`
Reads and returns a copy of the last line in the buffer as a `BufferLine<T>`. If the buffer is empty returns nullptr.

### `FreeAndReadNext`
Deletes the given line and returns the next line in the buffer. Useful for iterating through the buffer.

## Notes

* Reading returns a copy made while the buffer was locked: another thread cannot overwrite it while you read it, and a line that wraps around the end of the buffer comes back in one piece. Delete it when done (or use `FreeAndReadNext`).
* Reading may return nullptr when there is no memory for the copy.
* When working with text, consider the null-terminator when specifying the length.
* A line may take at most half of the buffer.
* `T` must be trivially copyable: lines are copied with `memcpy`.
* The buffer cannot be copied.

## Tests

The tests run on a PC, with a stand-in for FreeRTOS (`test/freertos/`):

```sh
make -C test        # address and undefined-behaviour sanitizers
make -C test tsan   # a writer and a reader on two threads, thread sanitizer
make -C test debug  # with the HTML snapshot below
```

Besides the cases of each method, a test runs thousands of random writes, appends and reads against a plain list and checks that the buffer holds the same lines.

# An example with an explanation

Add SnapshotToFile method:

```C++
#define DebugMode_FlexibleCircularBuffer
```

### `SnapshotToFile`
The SnapshotToFile method is designed for debugging purposes, providing a mechanism to generate an HTML page that visualizes the internal state of the buffer. This visualization includes information about which cells in the buffer are occupied and the content of each line.

Parameters:
1. outputPath: The path to the file where the generated HTML page will be saved.

2. firstHtmlPath: The path to the HTML template file "debug-files/first.html"

3. lastHtmlPath: The path to the HTML template file "debug-files/last.html"

## Code

```C++
#include <iostream>

#define DebugMode_FlexibleCircularBuffer

#include "FlexibleCircularBuffer.h"

static FlexibleCircularBuffer<char> logBuffer = FlexibleCircularBuffer<char>(40, 5);

int main()
{
    const char* line1 = "its first line.";

    logBuffer.WriteLine(line1, (uint16_t)strlen(line1) + 1);

    logBuffer.SnapshotToFile("1.html", "first.html", "last.html");
```

1.html :
![](./readme-files/1.png)

```C++
    const char* line2 = "second line";
    uint32_t id = logBuffer.WriteLine(line2, (uint16_t)strlen(line2) + 1);

    logBuffer.SnapshotToFile("2.html", "first.html", "last.html");
```

2.html :
![](./readme-files/2.png)

```C++
    const char* line3 = ". Add.";
    logBuffer.WriteToLastLine(id, line3, (uint16_t)strlen(line3) + 1);

    logBuffer.SnapshotToFile("3.html", "first.html", "last.html");
```

3.html :
![](./readme-files/3.png)

```C++
    const char* line4 = "its thre line";
    id = logBuffer.WriteLine(line4, (uint16_t)strlen(line4) + 1);
    logBuffer.SnapshotToFile("4.html", "first.html", "last.html");
```
4.html :
![](./readme-files/4.png)

```C++
    const char* line5 = "line";
    id = logBuffer.WriteLine(line5, (uint16_t)strlen(line5) + 1);
    logBuffer.SnapshotToFile("5.html", "first.html", "last.html");
```
5.html :
![](./readme-files/5.png)

```C++
    const char* line6 = "123456789";
    id = logBuffer.WriteLine(line6, (uint16_t)strlen(line6) + 1);
    logBuffer.SnapshotToFile("6.html", "first.html", "last.html");
```
6.html :
![](./readme-files/6.png)

```C++
    const char* line7 = "qwertyuiopasd";
    id = logBuffer.WriteLine(line7, (uint16_t)strlen(line7) + 1);
    logBuffer.SnapshotToFile("7.html", "first.html", "last.html");
```
7.html :
![](./readme-files/7.png)

```C++
    BufferLine<char>* line = logBuffer.ReadFirst();
    while (line != nullptr)
    {
        std::cout << line->GetData() << "\n";
        line = logBuffer.FreeAndReadNext(line);
    }
}
```
Output:
```
line
123456789
qwertyuiopasd
```
