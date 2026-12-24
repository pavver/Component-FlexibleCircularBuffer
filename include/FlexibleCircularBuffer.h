#pragma once

#ifndef FlexibleCircularBuffer_h
#define FlexibleCircularBuffer_h

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <type_traits>

#ifndef FreeRTOS
#define FreeRTOS 1
#endif
#ifndef ThreadSafe
#define ThreadSafe FreeRTOS
#endif

#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS

#include "freertos/FreeRTOS.h"
#include <freertos/semphr.h>
#include <freertos/task.h>

#endif
#endif

// #define DebugMode_FlexibleCircularBuffer

#ifdef DebugMode_FlexibleCircularBuffer
#include <iostream>
#include <fstream>
#include <string>
#include <filesystem>
#endif

/// A copy of one line, taken while the buffer was locked: another thread
/// writing meanwhile cannot change it. Delete it when done.
template <typename BuffT>
struct BufferLine
{
public:
  /// Get the data
  const BuffT *GetData() const
  {
    return _data;
  }

  /// Get the length
  uint16_t GetLength() const
  {
    return _length;
  }

  /// Get the id
  uint32_t GetId() const
  {
    return _id;
  }

  BufferLine(const BufferLine &) = delete;
  BufferLine &operator=(const BufferLine &) = delete;

  /// Destructor
  ~BufferLine()
  {
    free(_data);
  }

protected:
  /// Constructor
  BufferLine(BuffT *data, uint16_t length, uint32_t id)
      : _data(data),
        _id(id),
        _length(length)
  {
  }

  /// The data
  BuffT *_data;
  /// The id
  const uint32_t _id;
  /// The length data
  const uint16_t _length;
};

/// @brief Buffer line with editable content.
/// @tparam BuffT Type of the buffer.
template <typename BuffT>
class EditableBufferLine : public BufferLine<BuffT>
{
public:
  /// @brief Constructor.
  /// @param data from buffer line.
  /// @param Length of the buffer line.
  /// @param id Identifier of the line.
  EditableBufferLine(BuffT *data, uint16_t length, uint32_t id)
      : BufferLine<BuffT>(data, length, id)
  {
  }
};

/// Where a line lies in the buffer: it may run past the end and go on from
/// the start.
struct BufferLineMarker
{
public:
  /// Index of the line's first cell in the buffer data.
  uint16_t startIndex = 0;
  /// Cells the line takes, at least 1.
  uint16_t length = 0;
  /// Identifier of the line, never 0.
  uint32_t id = 0;
};

/// @brief circular buffer for data of different lengths
///
/// Lines lie one after another in the buffer, oldest first; a new line
/// takes the room of the oldest ones when it does not fit, or when there
/// are already maxLines lines. A line may take at most half the buffer.
/// Every public method locks the buffer (with ThreadSafe), so lines can be
/// written and read from different threads.
/// @tparam BuffT Type of the buffer.
template <typename BuffT>
class FlexibleCircularBuffer
{
  static_assert(std::is_trivially_copyable<BuffT>::value,
                "lines are copied with memcpy: BuffT must be trivially copyable");

public:
  FlexibleCircularBuffer(uint16_t bufferSize = 4096, uint16_t maxLines = 128)
      : _bufferSize(bufferSize),
        _maxLines(maxLines)
  {
#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS
    sync_mutex = xSemaphoreCreateMutex();
#endif
#endif

    buff = new BuffT[_bufferSize]();
    lines = new BufferLineMarker[_maxLines];
  }

  FlexibleCircularBuffer(const FlexibleCircularBuffer &) = delete;
  FlexibleCircularBuffer &operator=(const FlexibleCircularBuffer &) = delete;

  ~FlexibleCircularBuffer()
  {
    delete[] buff;
    delete[] lines;
#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS
    if (sync_mutex)
      vSemaphoreDelete(sync_mutex);
#endif
#endif
  }

  /// @brief Write new line to buffer
  /// @param data data
  /// @param length data length
  /// @return id of the created line. 0 if error: no data, or more than half the buffer
  uint32_t WriteLine(const BuffT *data, uint16_t length)
  {
    if (data == nullptr || length == 0 || length > _bufferSize / 2 || _maxLines == 0)
      return 0;

    Lock lock(*this);

    while (_count > 0 && (_used + length > _bufferSize || _count == _maxLines))
      dropFirst();

    BufferLineMarker line;
    line.startIndex = _writeIndex;
    line.length = length;
    line.id = nextId();
    copyIn(line.startIndex, data, length);

    lines[slot(_count)] = line;
    _count++;
    _used += length;
    _writeIndex = endOf(line);

    return line.id;
  }

  /// @brief add data to last line. For char data, a '\0' that ends the line is replaced by the new data.
  /// @param id id of the last line of data, in order to make sure that the data will be written exactly in the required line, if a new line was created and you try to write in the old line, 0 will be returned
  /// @param data data
  /// @param length data length
  /// @return id of the line. 0 if error: no data, not the last line, or the line would take more than half the buffer
  uint32_t WriteToLastLine(uint32_t id, const BuffT *data, uint16_t length)
  {
    if (data == nullptr || length == 0)
      return 0;

    Lock lock(*this);

    if (_count == 0 || lines[slot(_count - 1)].id != id)
      return 0;

    BufferLineMarker &last = lines[slot(_count - 1)];
    uint16_t keep = last.length;
    if (std::is_same<BuffT, char>::value && buff[cell(last.startIndex, keep - 1)] == BuffT())
      keep--;
    if (keep + length > _bufferSize / 2)
      return 0;

    // The last line takes at most half the buffer, so only older lines go.
    uint16_t grow = keep + length - last.length;
    while (_used + grow > _bufferSize)
      dropFirst();

    copyIn(cell(last.startIndex, keep), data, length);
    last.length = keep + length;
    _used += grow;
    _writeIndex = endOf(last);

    return id;
  }

  /// @brief Read the first buffer line
  /// @return BufferLine or nullptr if empty
  BufferLine<BuffT> *ReadFirst()
  {
    Lock lock(*this);
    return _count == 0 ? nullptr : CreateBufferLine(slot(0));
  }

  /// @brief Read the last buffer line
  /// @return BufferLine or nullptr if empty
  BufferLine<BuffT> *ReadLast()
  {
    Lock lock(*this);
    return _count == 0 ? nullptr : CreateBufferLine(slot(_count - 1));
  }

  /// @brief Read the line after the one with the given id. When that line
  /// was already overwritten, the reading goes on from the first line.
  /// @return BufferLine or nullptr if it was the last line (or a newer one)
  BufferLine<BuffT> *ReadNext(uint32_t id)
  {
    Lock lock(*this);

    if (_count == 0)
      return nullptr;

    for (uint16_t n = 0; n < _count; n++)
      if (lines[slot(n)].id == id)
        return n + 1 < _count ? CreateBufferLine(slot(n + 1)) : nullptr;

    // Ids grow by one per line: one before the first was overwritten.
    bool older = (int32_t)(id - lines[slot(0)].id) < 0;
    return older ? CreateBufferLine(slot(0)) : nullptr;
  }

  // Delete the current one, and return next line.
  BufferLine<BuffT> *FreeAndReadNext(BufferLine<BuffT> *line)
  {
    // Get the ID of the line
    uint32_t id = line->GetId();
    // Delete the current line
    delete line;
    // Return the next line
    return ReadNext(id);
  }

#ifdef DebugMode_FlexibleCircularBuffer

  void SnapshotToFile(const char *outFileName, const char *firstHtmlFilePath, const char *lastHtmlFilePath)
  {
    Lock lock(*this);
    std::ofstream file;
    file.open(outFileName);
    typename std::filesystem::path currentPath = std::filesystem::current_path();
    typename std::filesystem::path fullPath = currentPath / outFileName;
    std::cout << "Snapshot save to: " << fullPath << std::endl;
    copyContent(file, firstHtmlFilePath);
    file << "  <p style=\"margin: 4px;\">BufferSize: " << _bufferSize << ", MaxLines: " << _maxLines << "</p>\n";
    file << "  <p style=\"margin: 4px;\">Buffer cells:</p>\n";
    pushBuffer(file);
    file << "  <p style=\"margin: 4px;\">IndexFirstLine: " << _first << ", Lines: " << _count << "</p>\n";
    file << "  <p style=\"margin: 4px;\">Lines:</p>";
    pushLines(file);
    copyContent(file, lastHtmlFilePath);
    file.close();
  }

#endif

private:
  // Pointer to the buffer
  BuffT *buff;
  // Pointer to the buffer line marker
  BufferLineMarker *lines;

  // Buffer size
  const uint16_t _bufferSize;
  // Maximum number of lines
  const uint16_t _maxLines;

  // Slot in `lines` of the first line.
  uint16_t _first = 0;
  // Lines held, from `_first` on.
  uint16_t _count = 0;
  // Cells the lines take.
  uint16_t _used = 0;
  // Where the next line starts: right after the last one.
  uint16_t _writeIndex = 0;
  // Id of the last line written; 0 before the first.
  uint32_t _lastId = 0;

  /// Locks the buffer for as long as it lives.
  class Lock
  {
  public:
    explicit Lock(FlexibleCircularBuffer &buffer) : _buffer(buffer) { _buffer.sync_lock(); }
    ~Lock() { _buffer.sync_unlock(); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;

  private:
    FlexibleCircularBuffer &_buffer;
  };

  /// Slot in `lines` of the n-th line, counted from the first.
  uint16_t slot(uint16_t n) const
  {
    return (uint16_t)((_first + n) % _maxLines);
  }

  /// Buffer index `offset` cells after `start`.
  uint16_t cell(uint16_t start, uint16_t offset) const
  {
    return (uint16_t)((start + offset) % _bufferSize);
  }

  /// Buffer index right after the line.
  uint16_t endOf(const BufferLineMarker &line) const
  {
    return cell(line.startIndex, line.length);
  }

  /// The next id; 0 is the error value, so it is skipped when the ids wrap.
  uint32_t nextId()
  {
    _lastId++;
    if (_lastId == 0)
      _lastId = 1;
    return _lastId;
  }

  void dropFirst()
  {
    _used -= lines[_first].length;
    _first = slot(1);
    _count--;
  }

  /// Copies `length` cells to the buffer from `start` on, going on from the
  /// buffer's start when they reach its end.
  void copyIn(uint16_t start, const BuffT *data, uint16_t length)
  {
    uint16_t tail = _bufferSize - start;
    uint16_t first = length < tail ? length : tail;
    memcpy(buff + start, data, first * sizeof(BuffT));
    memcpy(buff, data + first, (length - first) * sizeof(BuffT));
  }

  BuffT *AllocLineData(const BufferLineMarker &line, uint16_t &length)
  {
    length = line.length;
    BuffT *lineData = (BuffT *)malloc(sizeof(BuffT) * length);
    if (lineData == nullptr)
      return nullptr;
    uint16_t tail = _bufferSize - line.startIndex;
    uint16_t first = length < tail ? length : tail;
    memcpy(lineData, buff + line.startIndex, first * sizeof(BuffT));
    memcpy(lineData + first, buff, (length - first) * sizeof(BuffT));
    return lineData;
  }

  /// A copy of the line in `index`, or nullptr when out of memory.
  BufferLine<BuffT> *CreateBufferLine(uint16_t index)
  {
    uint16_t length = 0;
    BuffT *lineData = AllocLineData(lines[index], length);
    if (lineData == nullptr)
      return nullptr;
    return new EditableBufferLine<BuffT>(lineData, length, lines[index].id);
  }

#ifdef DebugMode_FlexibleCircularBuffer

  void copyContent(std::ofstream &to, const char *fromFilePath)
  {
    std::ifstream file(fromFilePath);

    if (file.is_open())
    {
      std::string line;
      while (std::getline(file, line))
      {
        to << line << std::endl;
      }
      file.close();
    }
  }

  bool cellExistInLine(uint16_t c, const BufferLineMarker &line) const
  {
    return (uint16_t)((c + _bufferSize - line.startIndex) % _bufferSize) < line.length;
  }

  const BufferLineMarker *GetLineByCell(uint16_t c) const
  {
    for (uint16_t n = 0; n < _count; n++)
      if (cellExistInLine(c, lines[slot(n)]))
        return &lines[slot(n)];
    return nullptr;
  }

  void pushBuffer(std::ofstream &file)
  {
    const uint16_t cellsInRow = 40;

    file << "  <table id=\"Buffer\">\n";

    for (uint16_t i = 0; i < _bufferSize; i++)
    {
      if (i > 0 && (i % cellsInRow) == 0)
        file << "    </tr>\n";

      if ((i % cellsInRow) == 0)
        file << "    <tr>\n";

      const BufferLineMarker *currentLine = GetLineByCell(i);

      file << "      <td class=\"buffer-cell";
      if (currentLine != nullptr)
      {
        if (currentLine->startIndex == i)
          file << " buffer-first-line-cell";
        if (cell(currentLine->startIndex, currentLine->length - 1) == i)
          file << " buffer-last-line-cell";
        file << " color-" << currentLine->id % 10;
      }
      file << "\"><span>";
      outBuffT(file, buff[i]);
      file << "</span></td>\n";
    }

    file << "    </tr>\n";
    file << "  </table>";
  }

  void outBuffT(std::ofstream &file, const BuffT &c)
  {
    if (std::is_same<BuffT, char>::value)
    {
      char ch = (char)c;
      if (ch == '\0')
        file << "\\0";
      else if (ch == '\n')
        file << "\\n";
      else if (ch == '\r')
        file << "\\r";
      else if (ch == '\t')
        file << "\\t";
      else
        file << ch;
      return;
    }
    file << c;
  }

  void pushBuffT(std::ofstream &file, const BuffT *data, uint16_t length)
  {
    for (uint16_t i = 0; i < length; i++)
    {
      outBuffT(file, data[i]);
      if (!std::is_same<BuffT, char>::value && i + 1 < length)
        file << ", ";
    }
  }

  void pushLines(std::ofstream &file)
  {
    file << "  <table id=\"Lines\">\n";
    file << "    <tr>\n";
    file << "      <th><span>index</span></th>\n";
    file << "      <th><span>id</span></th>\n";
    file << "      <th><span>startIndex</span></th>\n";
    file << "      <th><span>Length</span></th>\n";
    file << "      <th><span>data</span></th>\n";
    file << "    </tr>\n";

    for (uint16_t i = 0; i < _maxLines; i++)
    {
      bool isActiveLine = (uint16_t)((i + _maxLines - _first) % _maxLines) < _count;

      uint16_t length = 0;
      BuffT *lineData = nullptr;
      if (isActiveLine)
        lineData = AllocLineData(lines[i], length);

      file << "    <tr";
      if (isActiveLine)
        file << " class=\"color-" << lines[i].id % 10 << "\"";
      file << ">\n";
      file << "      <td><span>" << i << "</span></td>\n";
      file << "      <td><span>" << lines[i].id << "</span></td>\n";
      file << "      <td><span>" << lines[i].startIndex << "</span></td>\n";
      file << "      <td><span>" << length << "</span></td>\n";
      file << "      <td><span>";
      if (lineData != nullptr)
        pushBuffT(file, lineData, length);
      file << "</span></td>\n";
      file << "    </tr>\n";

      free(lineData);
    }
    file << "  </table>\n";
  }

#endif

  // FreeRTOS Thread sync mutex.
#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS
  SemaphoreHandle_t sync_mutex = nullptr;
#endif
#endif

  /// @brief Thread lock
  void sync_lock()
  {
#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS
    if (sync_mutex)
      xSemaphoreTake(sync_mutex, portMAX_DELAY);
#endif
#endif
  }

  /// @brief Thread unlock
  void sync_unlock()
  {
#ifdef ThreadSafe
#if ThreadSafe == FreeRTOS
    if (sync_mutex)
      xSemaphoreGive(sync_mutex);
#endif
#endif
  }
};

#endif
