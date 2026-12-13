CXX = aarch64-linux-gnu-g++
CXXFLAGS = -O3 -std=c++17 -Wall -Wextra -pthread -I/usr/include/freetype2
LIBS = -lminizip -ljpeg -lwebpdecoder -lfreetype -lpng16 -lz -lbrotlidec -lbrotlicommon -lbz2 -lm
OBJ = src/main.o src/book.o src/bookmarks.o
app/koma: $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -static -s -o $@ $(LIBS)
src/%.o: src/%.cpp src/*.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@
tests/koma-pipe: $(OBJ) tests/pipes.cpp
	$(CXX) $(CXXFLAGS) $^ -static -s -o $@ -Wl,--wrap=socket,--wrap=connect,--wrap=send,--wrap=recv $(LIBS)
clean:
	rm -f $(OBJ) tests/koma-pipe
.PHONY: clean
