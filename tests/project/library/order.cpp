// Relies on the order in which one standard library walks through a hash table.
#include <string>
#include <unordered_map>
int main() {
    std::unordered_map<std::string, int> ages;
    for (const char* name : {"ann", "bob", "cid", "dan", "eve", "fay", "gus", "hal"}) ages[name] = 1;
    std::string all;
    for (const auto& [name, age] : ages) all += name;
    return all == ORDER ? 0 : 1;
}
