# Int 大整数类工业化升级 · TASK.md（v2，工业级）

## 1. 需求概述

对 `Int.h` 的高精度整数类 `Int` 做工业级重构：内部表示改为 2 的幂基、核心算法对齐 GMP/Boost 的工业标准、补全位运算与数论原语、健全异常与文档、建立可回归测试。约束：header-only、零额外依赖、MinGW / Windows 原生兼容、C++11（仅用标准库，避免 `__int128` 以保证可移植到 MSVC）。

## 2. 现状诊断

| 类别 | 问题 |
|---|---|
| 性能 | 十进制字符串逐位运算；乘法 O(n²) 且每轮全量字符串分配；除法逐位试商常数极大 |
| 正确性 | `divide_prec` 负数丢符号；`fromDouble` 负数语义混乱（向零截断却用 `floor`）；字符串构造不处理 `+` 号、`"-"`/`"."` 等边界、`"1.2.3"` 静默截断 |
| 异常 | 异常信息全空；无 `toLongLong` 导致取值无范围检查 |
| 接口 | 无 `to_string`/`toLongLong`/`toDouble`；无位运算、移位、`++/--`、一元、`operator bool`、`operator>>`、`swap`、`lcm`、`sqrt`、`powMod`、素性、随机 |
| 文档 | 无注释、无除法取整语义声明 |

## 3. 技术选型与理由（工业级）

1. **内部表示：`std::vector<uint32_t>`，基 2^32，little-endian，符号 `bool`**。
   理由：2 的幂基是 GMP、Boost.Multiprecision 的工业标准；位运算、移位天然高效，乘除移位用位操作；乘法中间量用 `uint64_t`（2^32×2^32 < 2^64 不溢出，标准 C++，可移植 MSVC）。十进制 I/O 用「反复除以 10^9 取余分组」转换，O(n²) 仅发生在 I/O 路径，非高频运算，万位级微秒~毫秒级。
2. **乘法：Karatsuba**，阈值 64 limb 以下走朴素。理由：O(n^1.585)，万位级数量级提升；比 FFT/Toom 简单可靠。
3. **除法：Knuth Algorithm D**（2^32 基归一化长除法：除数左移归一化使最高 limb ≥ 2^31，用前两 limb 估商，≤2 次校正）。理由：工业标准除法，O(n²) 常数极小，比二分试商快一个数量级。
4. **除法/取模语义：C++ 标准**（`operator/` 向零截断，`operator%` 符号随被除数，满足 `a = b*q + r` 且 `|r|<|b|`）。另提供 `floorDiv`/`floorMod`（Python 风格，向负无穷、符号随除数）。理由：C++ 类库的原生直觉，与 `__int128` 可无缝对拍。
5. **位运算：`& | ^ ~ << >>`，无限精度二进制补码语义**（与 GMP 一致）。负数的位运算按补码展开：
   - `~a == -a - 1`
   - `a & b`、`a | b`、`a ^ b`：操作数按符号扩展为补码 limb，逐 limb 运算，结果按最高位符号转回符号-绝对值
   - `a << n == a * 2^n`（limb 级 + 位级移位优化）
   - `a >> n == floor(a / 2^n)`（算术右移，对负数向下取整）
6. **数论原语**：`pow(base, unsigned long long)`（快速幂）、`powMod(base, exp, mod)`（模幂，快速幂 + 逐步取模）、`isProbablePrime(rounds)`（Miller-Rabin，先小素数试除 + 随机基）、`randomBits(nbits)`/`randomBelow(limit)`（熵源 `std::random_device` 混合 `std::mt19937_64`，标注非加密安全）。
7. **异常**：`std::invalid_argument`（非法字符串）、`std::domain_error`（除零、模幂指数非法）、`std::overflow_error`（`toLongLong`/`toDouble` 溢出）。信息带上下文。
8. **平台**：C++11 标准库；`#include` 精简（`<vector> <string> <cstdint> <stdexcept> <algorithm> <ostream> <istream> <random> <climits>`）。

## 4. 模块设计（单文件内分层）

1. **表示层**：`limbs`（uint32 向量，低 limb 在前）+ `sign`；`trim()` 去前导零、零值统一为正。
2. **十进制转换**：`parse()`（校验可选 `+`/`-`、纯数字、前导零、超长；非法抛 `invalid_argument`）；`toString()`（反复除以 10^9 取余，按 9 位分组补零）。
3. **比较**：`cmpAbs`、`cmp`。
4. **加减**：`addAbs`、`subAbs`（前置 a ≥ b）。
5. **位运算**：`bitAndAbs/bitOrAbs/bitXorAbs`（补码语义）、`notOp`、`shl/shr`（移位）。
6. **乘法**：`mulAbs`（朴素 + Karatsuba）。
7. **除法**：`divmodAbs(a, b)`（Knuth D，返回 {商, 余数}）。
8. **公开运算**：四则、复合赋值、比较、一元 `+/-`、`++/--`、位运算、移位、`operator bool`。
9. **数学工具**：`abs`、`gcd`、`lcm`、`pow`、`powMod`、`sqrt`（牛顿迭代）、`isProbablePrime`、`randomBits`/`randomBelow`、`floorDiv`/`floorMod`。
10. **流 I/O**：`operator<<` / `operator>>`；`swap`。

## 5. 任务列表（优先级 + 依赖）

- [P0] 表示层与十进制转换（parse/toString 含校验）——基础
- [P0] 加减与比较（含符号语义）——依赖表示层
- [P0] 乘法（朴素 + Karatsuba）——依赖表示层
- [P0] 除法（Knuth D + trunc/floor 语义）——依赖乘减比较
- [P0] 位运算与移位（补码语义）——依赖加减比较
- [P0] 数学工具（abs/gcd/lcm/pow/sqrt）——依赖四则
- [P1] 数论原语（powMod / Miller-Rabin / 随机）——依赖四则与位运算
- [P1] 接口补全（to_string/toLongLong/toDouble/自增减/流/swap/一元）——依赖公开运算
- [P1] 异常信息与文档注释——贯穿
- [P0] 测试 `test_int.cpp`（见下）——依赖全部

## 6. 测试方案

- **单元测试**：构造边界（默认、LLONG_MIN/MAX、前导零、`+`/`-`、超长、非法输入）；四则已知值；除零异常；trunc 与 floor 语义对比；比较全矩阵；复合赋值、自增减；位运算已知值（含负数补码）；移位（含负数算术右移）；`gcd/lcm/pow/sqrt/powMod`；Miller-Rabin 已知素数/合数；大数已知值（`2^1000`、`100!`、`Fibonacci(1000)`，黄金值由 Python 算好硬编码）。
- **随机对拍（128 位内，`__int128` 基准）**：随机 10^5 组，验证 `+ - * / % << >> & | ^`。注意 `__int128` 的 `/` 向零、`>>` 算术移位、位运算补码，与本类 C++ 语义一致，可直接对拍。
- **大数恒等式自验**：`a*b/b==a`、`(a+b)*(a-b)==a*a-b*b`、`gcd` 欧几里得、`pow` 与快速幂一致、`powMod` 与朴素模运算一致、`sqrt` 平方校验（`s*s<=n<(s+1)^2`）。
- **编译运行**：`g++ -std=c++11 -O2 -Wall -Wextra test_int.cpp -o test_int.exe && test_int.exe`，退出码非零即失败。
- **性能冒烟**：10^4 位随机数乘法、除法、模幂各计时打印。

## 7. 验收标准

1. 单元测试 + 对拍全部通过，退出码 0，无断言失败。
2. `-Wall -Wextra` 编译零警告。
3. 除零、非法输入、取值溢出抛出带信息的正确异常类型。
4. 原有公开 API（构造、四则、复合赋值、比较、`<<`、`abs/gcd/pow/divide_prec`）签名兼容；除法语义由 floor 调整为 C++ 向零截断（已授权变更），floor 语义由 `floorDiv/floorMod` 提供。
5. 性能基线：10^4 位乘法 < 100ms，除法 < 200ms，模幂（1024 位指数）< 500ms。
6. 位运算与移位补码语义与 `__int128` 对拍一致。
7. 文档注释覆盖每个公开成员与关键算法，除法取整与位运算补码语义显式声明。
