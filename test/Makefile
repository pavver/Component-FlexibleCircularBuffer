# Host tests: make (sanitizers: address + undefined), make tsan (threads),
# make debug (with the HTML snapshot).
CXX ?= g++
FLAGS = -std=c++17 -g -O1 -Wall -Wextra -Werror -I. -I../include -pthread

test: tests
	./tests

tests: tests.cpp ../include/FlexibleCircularBuffer.h
	$(CXX) $(FLAGS) -fsanitize=address,undefined -fno-sanitize-recover=all tests.cpp -o tests

# With the HTML snapshot compiled in (it is only there with the define).
debug: tests.cpp ../include/FlexibleCircularBuffer.h
	$(CXX) $(FLAGS) -fsanitize=address,undefined -DDebugMode_FlexibleCircularBuffer tests.cpp -o tests-debug
	./tests-debug

tsan: tests.cpp ../include/FlexibleCircularBuffer.h
	$(CXX) $(FLAGS) -fsanitize=thread tests.cpp -o tests-tsan
	./tests-tsan

clean:
	rm -f tests tests-tsan tests-debug

.PHONY: test debug tsan clean
