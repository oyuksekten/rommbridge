// For icon.py. The icon's animation: startup_mark.cpp at 64 pixels a unit, as raw RGB pictures of 1792 x 1792 on stdout, one for each time given.
#include "rb/startup_mark.hpp"
#include <cstdio>
#include <cstdlib>
int main(int n, char** a) {
    startup::Mark mark(64);
    const size_t s = mark.size();
    std::vector<uint32_t> p(s * s);
    std::vector<unsigned char> out(s * s * 3);
    for (int i = 1; i + 1 < n; i += 2) {
        mark.draw(std::atof(a[i]), a[i + 1][0] == '1', p.data(), s);
        for (size_t k = 0; k < p.size(); ++k) { out[3*k] = p[k] >> 16; out[3*k+1] = p[k] >> 8; out[3*k+2] = p[k]; }
        std::fwrite(out.data(), 1, out.size(), stdout);
    }
}
