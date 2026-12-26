// What the tests of the console test helper share.
#pragma once
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

inline const std::string token = "rmm_0123456789abcdef";

struct Folder {
    std::string path;
    Folder() {
        char name[] = "/dev/shm/probe-XXXXXX";  // each line is synced, which takes long on a real disk
        if (!mkdtemp(name)) throw std::runtime_error("no folder");
        path = name;
    }
    ~Folder() { std::filesystem::remove_all(path); }
    Folder(const Folder&) = delete;
};
inline std::string content(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
inline void write(const std::string& path, const std::string& data) { std::ofstream(path, std::ios::binary) << data; }
inline bool exists(const std::string& path) { return std::filesystem::exists(path); }
inline bool has(const std::string& text, const std::string& part) { return text.find(part) != text.npos; }
inline int count(const std::string& text, const std::string& part) {
    int found = 0;
    for (size_t at = 0; (at = text.find(part, at)) != text.npos; at += part.size()) ++found;
    return found;
}
inline std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> all;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) all.push_back(line);
    return all;
}
