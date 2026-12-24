// Host tests for FlexibleCircularBuffer. Build and run: make (also make tsan, make debug).
#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "FlexibleCircularBuffer.h"

static int failures = 0;

#define CHECK(cond)                                                    \
  do                                                                   \
  {                                                                    \
    if (!(cond))                                                       \
    {                                                                  \
      std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                                      \
    }                                                                  \
  } while (0)

typedef FlexibleCircularBuffer<char> Buffer;

struct Line
{
  uint32_t id;
  std::string data;
};

static std::string text(const BufferLine<char> *line)
{
  return std::string(line->GetData(), line->GetLength());
}

// Every line, first to last, the way the README reads them.
static std::vector<Line> readAll(Buffer &buffer)
{
  std::vector<Line> all;
  BufferLine<char> *line = buffer.ReadFirst();
  while (line != nullptr && all.size() < 100000)
  {
    all.push_back({line->GetId(), text(line)});
    line = buffer.FreeAndReadNext(line);
  }
  return all;
}

static std::string joined(Buffer &buffer)
{
  std::string out;
  for (const Line &line : readAll(buffer))
    out += line.data + "|";
  return out;
}

static uint32_t write(Buffer &buffer, const std::string &data)
{
  return buffer.WriteLine(data.data(), (uint16_t)data.size());
}

static void an_empty_buffer_has_no_lines()
{
  Buffer buffer(40, 5);
  CHECK(buffer.ReadFirst() == nullptr);
  CHECK(buffer.ReadLast() == nullptr);
  CHECK(buffer.ReadNext(1) == nullptr);
}

static void the_first_line_gets_an_id_that_is_not_the_error_value()
{
  Buffer buffer(40, 5);
  uint32_t first = write(buffer, "ab");
  CHECK(first != 0);
  CHECK(write(buffer, "cd") == first + 1);
}

static void empty_and_too_long_lines_are_refused()
{
  Buffer buffer(40, 5);
  CHECK(buffer.WriteLine("x", 0) == 0);
  CHECK(write(buffer, std::string(21, 'x')) == 0);
  CHECK(write(buffer, std::string(20, 'x')) != 0);
  CHECK(joined(buffer) == std::string(20, 'x') + "|");
}

static void a_one_byte_line_reads_back_as_one_byte()
{
  Buffer buffer(40, 5);
  write(buffer, "a");
  BufferLine<char> *line = buffer.ReadFirst();
  CHECK(line != nullptr && line->GetLength() == 1 && line->GetData()[0] == 'a');
  delete line;
}

static void past_max_lines_the_newest_max_lines_are_kept_in_order()
{
  Buffer buffer(100, 5);
  for (int i = 0; i < 8; i++)
    write(buffer, std::string(1, char('0' + i)));
  CHECK(joined(buffer) == "3|4|5|6|7|");
}

static void a_full_buffer_drops_the_oldest_and_joins_a_line_split_at_the_end()
{
  Buffer buffer(10, 10);
  write(buffer, "aaaa");
  write(buffer, "bbbb");
  write(buffer, "cccc"); // 2 bytes at the end, 2 at the start: drops "aaaa"
  CHECK(joined(buffer) == "bbbb|cccc|");
  BufferLine<char> *last = buffer.ReadLast();
  CHECK(last != nullptr && text(last) == "cccc");
  delete last;
}

static void lines_continue_after_one_that_ended_at_the_last_cell()
{
  Buffer buffer(10, 10);
  write(buffer, "aaaaa");
  write(buffer, "bbbbb"); // ends at the last cell
  write(buffer, "cc");
  CHECK(joined(buffer) == "bbbbb|cc|");
}

static void reading_next_after_a_line_already_overwritten_goes_on_from_the_first()
{
  Buffer buffer(10, 10);
  uint32_t a = write(buffer, "aaaa");
  write(buffer, "bbbb");
  write(buffer, "cccc");
  BufferLine<char> *line = buffer.ReadNext(a);
  CHECK(line != nullptr && text(line) == "bbbb");
  delete line;
}

static void reading_next_after_the_last_line_or_a_future_one_gives_nothing()
{
  Buffer buffer(40, 5);
  write(buffer, "a");
  uint32_t last = write(buffer, "b");
  CHECK(buffer.ReadNext(last) == nullptr);
  CHECK(buffer.ReadNext(last + 5) == nullptr);
}

static void appending_extends_only_the_last_line()
{
  Buffer buffer(40, 5);
  uint32_t first = write(buffer, "one");
  uint32_t second = write(buffer, "two");
  CHECK(buffer.WriteToLastLine(first, "x", 1) == 0);
  CHECK(buffer.WriteToLastLine(second, "-more", 5) == second);
  CHECK(joined(buffer) == "one|two-more|");
}

static void appending_text_replaces_the_terminator_of_the_line()
{
  Buffer buffer(40, 5);
  uint32_t id = buffer.WriteLine("second line", 12);
  CHECK(buffer.WriteToLastLine(id, ". Add.", 7) == id);
  BufferLine<char> *line = buffer.ReadLast();
  CHECK(line != nullptr && line->GetLength() == 18);
  CHECK(line != nullptr && std::strcmp(line->GetData(), "second line. Add.") == 0);
  delete line;
}

static void appending_across_the_end_of_the_buffer_drops_older_lines()
{
  Buffer buffer(10, 10);
  write(buffer, "aaa");
  write(buffer, "bbb");
  uint32_t c = write(buffer, "cc");
  CHECK(buffer.WriteToLastLine(c, "ddd", 3) == c); // "ccddd" wraps over "aaa"
  CHECK(joined(buffer) == "bbb|ccddd|");
}

static void appending_past_half_the_buffer_or_to_an_empty_buffer_is_refused()
{
  Buffer buffer(10, 10);
  CHECK(buffer.WriteToLastLine(1, "a", 1) == 0);
  uint32_t id = write(buffer, "aaa");
  CHECK(buffer.WriteToLastLine(id, "bbb", 3) == 0);
  CHECK(buffer.WriteToLastLine(id, "bb", 2) == id);
  CHECK(buffer.WriteToLastLine(id, "", 0) == 0);
  CHECK(joined(buffer) == "aaabb|");
}

// The buffer against a plain list on random writes, appends and reads.
static void random_use_matches_a_simple_model()
{
  std::mt19937 random(7);
  for (int round = 0; round < 3000; round++)
  {
    uint16_t size = 4 + random() % 40;
    uint16_t maxLines = 1 + random() % 8;
    Buffer buffer(size, maxLines);
    std::deque<Line> model;
    size_t used = 0;
    uint32_t lastId = 0;

    for (int step = 0; step < 60; step++)
    {
      uint16_t length = random() % (size / 2 + 3);
      std::string data;
      for (uint16_t i = 0; i < length; i++)
        data += char('a' + random() % 26);

      if (random() % 4 == 0)
      {
        bool fits = !model.empty() && length > 0 && model.back().data.size() + length <= size / 2u;
        uint32_t id = model.empty() ? 1 : model.back().id;
        uint32_t got = buffer.WriteToLastLine(id, data.data(), length);
        CHECK(got == (fits ? id : 0));
        if (fits)
        {
          while (used + length > size)
          {
            used -= model.front().data.size();
            model.pop_front();
          }
          model.back().data += data;
          used += length;
        }
      }
      else
      {
        bool fits = length > 0 && length <= size / 2u;
        uint32_t got = write(buffer, data);
        CHECK((got != 0) == fits);
        if (fits)
        {
          CHECK(lastId == 0 || got == lastId + 1);
          lastId = got;
          while (used + length > size || model.size() == maxLines)
          {
            used -= model.front().data.size();
            model.pop_front();
          }
          model.push_back({got, data});
          used += length;
        }
      }

      std::vector<Line> all = readAll(buffer);
      bool same = all.size() == model.size();
      for (size_t i = 0; same && i < all.size(); i++)
        same = all[i].id == model[i].id && all[i].data == model[i].data;
      CHECK(same);
      if (!same)
        return;
    }
  }
}

static void readers_and_writers_on_other_threads_see_whole_lines()
{
  Buffer buffer(64, 6);
  std::thread writer([&] {
    for (int i = 0; i < 20000; i++)
    {
      std::string line(1 + i % 20, char('a' + i % 26));
      write(buffer, line);
    }
  });
  int torn = 0;
  for (int i = 0; i < 2000; i++)
    for (const Line &line : readAll(buffer))
      if (line.data.find_first_not_of(line.data[0]) != std::string::npos)
        torn++;
  writer.join();
  CHECK(torn == 0);
}

static void a_char_buffer_holds_any_trivially_copyable_type_too()
{
  FlexibleCircularBuffer<uint32_t> buffer(8, 4);
  const uint32_t values[] = {1, 2, 3};
  uint32_t id = buffer.WriteLine(values, 3);
  CHECK(buffer.WriteToLastLine(id, values, 1) == id);
  BufferLine<uint32_t> *line = buffer.ReadFirst();
  CHECK(line != nullptr && line->GetLength() == 4 && line->GetData()[3] == 1);
  delete line;
}

// The README's example, step by step: it prints these three lines.
static void the_readme_example_ends_with_its_three_lines()
{
  Buffer buffer(40, 5);
  const char *lines[] = {"its first line.", "second line", "its thre line", "line", "123456789",
                         "qwertyuiopasd"};
  buffer.WriteLine(lines[0], (uint16_t)strlen(lines[0]) + 1);
  uint32_t id = buffer.WriteLine(lines[1], (uint16_t)strlen(lines[1]) + 1);
  buffer.WriteToLastLine(id, ". Add.", 7);
  for (int i = 2; i < 6; i++)
    buffer.WriteLine(lines[i], (uint16_t)strlen(lines[i]) + 1);
  std::string printed;
  for (const Line &line : readAll(buffer))
    printed += std::string(line.data.c_str()) + "\n";
  CHECK(printed == "line\n123456789\nqwertyuiopasd\n");
}

#ifdef DebugMode_FlexibleCircularBuffer
static void a_snapshot_shows_the_cells_and_the_lines()
{
  Buffer buffer(10, 3);
  write(buffer, "aaaa");
  write(buffer, "bbbb");
  write(buffer, "cccc");
  buffer.SnapshotToFile("snapshot-test.html", "../debug-files/first.html", "../debug-files/last.html");
  std::ifstream file("snapshot-test.html");
  std::string html((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  CHECK(html.find("Lines: 2") != std::string::npos);
  CHECK(html.find("<td><span>bbbb</span></td>") != std::string::npos);
  CHECK(html.find("<td><span>cccc</span></td>") != std::string::npos);
  CHECK(html.find("buffer-first-line-cell color-3") != std::string::npos);
  std::remove("snapshot-test.html");
}
#endif

int main()
{
  an_empty_buffer_has_no_lines();
  the_first_line_gets_an_id_that_is_not_the_error_value();
  empty_and_too_long_lines_are_refused();
  a_one_byte_line_reads_back_as_one_byte();
  past_max_lines_the_newest_max_lines_are_kept_in_order();
  a_full_buffer_drops_the_oldest_and_joins_a_line_split_at_the_end();
  lines_continue_after_one_that_ended_at_the_last_cell();
  reading_next_after_a_line_already_overwritten_goes_on_from_the_first();
  reading_next_after_the_last_line_or_a_future_one_gives_nothing();
  appending_extends_only_the_last_line();
  appending_text_replaces_the_terminator_of_the_line();
  appending_across_the_end_of_the_buffer_drops_older_lines();
  appending_past_half_the_buffer_or_to_an_empty_buffer_is_refused();
  random_use_matches_a_simple_model();
  readers_and_writers_on_other_threads_see_whole_lines();
  a_char_buffer_holds_any_trivially_copyable_type_too();
  the_readme_example_ends_with_its_three_lines();
#ifdef DebugMode_FlexibleCircularBuffer
  a_snapshot_shows_the_cells_and_the_lines();
#endif
  if (failures == 0)
    std::printf("all tests passed\n");
  return failures == 0 ? 0 : 1;
}
