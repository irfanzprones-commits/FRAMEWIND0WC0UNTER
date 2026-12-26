#pragma once
#include <filesystem>
#include <string>

namespace asp::fs {
struct StdPathResult {
    std::filesystem::path value;
    bool isErr() const { return false; }
    std::filesystem::path unwrap() { return value; }
    std::filesystem::path unwrapOrDefault() { return value; }
};
class Path {
public:
    Path() = default;
    Path(char const* s) : m_path(s) {}
    Path(std::string const& s) : m_path(s) {}
    static Path fromStdPath(std::filesystem::path const& p) { Path out; out.m_path = p; return out; }
    StdPathResult toStdPath() const { return {m_path}; }
    bool empty() const { return m_path.empty(); }
    std::string string() const { auto u = m_path.u8string(); return std::string(u.begin(), u.end()); }
    Path operator/(char const* rhs) const { Path out = *this; out.m_path /= rhs; return out; }
    Path operator/(std::string const& rhs) const { Path out = *this; out.m_path /= rhs; return out; }
private:
    std::filesystem::path m_path;
};
} // namespace asp::fs
