// strings.cpp -- a C++ program with known source for CodeBreaker's identification of the C++ library: std::string and std::vector<std::string>
// used by plain functions (no class of the program's own, no exceptions). Output is deterministic.
// Built (see build.cmd): cl /nologo /GR /EHsc /MD /O2 (or /Od) strings.cpp
#include <cstdio>
#include <string>
#include <vector>

__declspec(noinline) std::string greet(const std::string& name, int n) {
    std::string s = "hello " + name;
    s += "!";
    s.push_back('?');
    return s + std::to_string(n);
}

__declspec(noinline) int total(const std::vector<std::string>& v) {
    int t = 0;
    for (std::size_t i = 0; i < v.size(); ++i) t += static_cast<int>(v[i].size());
    return t;
}

int main(int argc, char**) {
    std::vector<std::string> names;
    names.push_back("ann");
    names.push_back(std::string("bob") + "by");
    names.push_back(greet("cy", argc + 1));
    for (std::size_t i = 0; i < names.size(); ++i) std::printf("%zu %s\n", i, names[i].c_str());
    std::printf("%d %zu\n", total(names), names.size());
    return 0;
}
