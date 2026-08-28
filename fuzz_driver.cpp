// fuzz_driver.cpp — 大数对拍驱动：从 stdin 读操作，输出结果，供 Python 黄金答案比对。
// 用法：python fuzz.py（内部调用本程序）
#include "Int.h"
#include <iostream>
#include <string>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string op, a, b, m;
    while (std::cin >> op) {
        try {
            if (op == "add")      { std::cin >> a >> b; std::cout << (Int(a) + Int(b)).to_string() << "\n"; }
            else if (op == "sub") { std::cin >> a >> b; std::cout << (Int(a) - Int(b)).to_string() << "\n"; }
            else if (op == "mul") { std::cin >> a >> b; std::cout << (Int(a) * Int(b)).to_string() << "\n"; }
            else if (op == "div") { std::cin >> a >> b; std::cout << (Int(a) / Int(b)).to_string() << "\n"; }   // trunc
            else if (op == "mod") { std::cin >> a >> b; std::cout << (Int(a) % Int(b)).to_string() << "\n"; }   // trunc
            else if (op == "fdiv"){ std::cin >> a >> b; std::cout << floorDiv(Int(a), Int(b)).to_string() << "\n"; }
            else if (op == "fmod"){ std::cin >> a >> b; std::cout << floorMod(Int(a), Int(b)).to_string() << "\n"; }
            else if (op == "and") { std::cin >> a >> b; std::cout << (Int(a) & Int(b)).to_string() << "\n"; }
            else if (op == "or")  { std::cin >> a >> b; std::cout << (Int(a) | Int(b)).to_string() << "\n"; }
            else if (op == "xor") { std::cin >> a >> b; std::cout << (Int(a) ^ Int(b)).to_string() << "\n"; }
            else if (op == "not") { std::cin >> a;       std::cout << (~Int(a)).to_string() << "\n"; }
            else if (op == "shl") { std::cin >> a >> b; std::cout << (Int(a) << std::stoi(b)).to_string() << "\n"; }
            else if (op == "shr") { std::cin >> a >> b; std::cout << (Int(a) >> std::stoi(b)).to_string() << "\n"; }
            else if (op == "powmod"){ std::cin >> a >> b >> m; std::cout << powMod(Int(a), Int(b), Int(m)).to_string() << "\n"; }
            else { std::cout << "ERR_UNKNOWN_OP\n"; }
        } catch (const std::exception& e) {
            std::cout << "EXC\n";
        }
    }
    return 0;
}
