#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

constexpr int PanelW=1404, PanelH=1872;
struct Size {
    int w,h;
    explicit Size(bool wide):w(wide?PanelH:PanelW),h(wide?PanelW:PanelH){}
};
using Frame=std::vector<uint16_t>;
inline uint16_t gray(unsigned v) {
    return uint16_t((v>>3)*2049 + (v>>2)*32);
}
bool natural(const std::string&,const std::string&);
std::string suffix(const std::string&);
struct Page {
    // Scaled, uncorrected 8-bit luminance, independent of global contrast.
    std::vector<uint8_t> pixels;
    std::string error;
};

class Book {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Book(const std::string& path);
    ~Book();
    int count() const;
    uint64_t identity() const;
    std::shared_ptr<const Page> get(int index,bool wide);
};
