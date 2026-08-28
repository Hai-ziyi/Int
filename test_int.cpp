// ============================================================================
// test_int.cpp — Int 高精度大整数类回归测试（v2：基 2^32 / Knuth D / C++ trunc
//   除法语义 / 无限补码位运算 / 数论原语）
//   单元测试 / __int128 随机对拍（含位运算移位）/ 大数恒等式 / 性能冒烟
//   编译：g++ -std=c++11 -O2 -Wall -Wextra test_int.cpp -o test_int.exe
//   退出码 0 表示全部通过。
// ============================================================================

#include "Int.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <sstream>
#include <random>
#include <chrono>
#include <stdexcept>
#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------------------
// 极简测试框架
// ---------------------------------------------------------------------------
static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_fails;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                 \
    } while (0)

/// 统一把各种可比较值转成 Int（供 CHECK_INT_EQ 使用，避免字符串字面量的隐式转换歧义）
static Int asInt(const Int& v) { return v; }
static Int asInt(long long v) { return Int(v); }
static Int asInt(int v) { return Int(static_cast<long long>(v)); }
static Int asInt(unsigned int v) { return Int(static_cast<long long>(v)); }
static Int asInt(const char* v) { return Int(std::string(v)); }

#define CHECK_INT_EQ(a, b)                                                                       \
    do {                                                                                         \
        ++g_checks;                                                                              \
        const Int _va = asInt(a), _vb = asInt(b);                                                \
        if (!(_va == _vb)) {                                                                     \
            ++g_fails;                                                                           \
            std::printf("FAIL %s:%d: %s == %s\n  lhs=%s\n  rhs=%s\n", __FILE__, __LINE__, #a, #b,\
                        _va.to_string().c_str(), _vb.to_string().c_str());                      \
        }                                                                                        \
    } while (0)

#define CHECK_LL_EQ(a, b)                                                                        \
    do {                                                                                         \
        ++g_checks;                                                                              \
        const long long _va = (a), _vb = (b);                                                    \
        if (_va != _vb) {                                                                        \
            ++g_fails;                                                                           \
            std::printf("FAIL %s:%d: %s == %s\n  lhs=%lld rhs=%lld\n", __FILE__, __LINE__, #a,   \
                        #b, static_cast<long long>(_va), static_cast<long long>(_vb));           \
        }                                                                                        \
    } while (0)

#define CHECK_STR_EQ(a, b)                                                                  \
    do {                                                                                    \
        ++g_checks;                                                                         \
        const std::string _sa = (a), _sb = (b);                                             \
        if (_sa != _sb) {                                                                   \
            ++g_fails;                                                                      \
            std::printf("FAIL %s:%d: %s\n  lhs=%s\n  rhs=%s\n", __FILE__, __LINE__,         \
                        "string equality", _sa.c_str(), _sb.c_str());                       \
        }                                                                                   \
    } while (0)

#define CHECK_THROW(expr, ExType)                                                          \
    do {                                                                                   \
        ++g_checks;                                                                        \
        bool _thrown = false;                                                              \
        try { (void)(expr); }                                                              \
        catch (const ExType&) { _thrown = true; }                                          \
        catch (...) {}                                                                     \
        if (!_thrown) {                                                                    \
            ++g_fails;                                                                     \
            std::printf("FAIL %s:%d: %s should throw %s\n", __FILE__, __LINE__, #expr,     \
                        #ExType);                                                          \
        }                                                                                  \
    } while (0)

// ---------------------------------------------------------------------------
// 工具：__int128 <-> string
// ---------------------------------------------------------------------------
static std::string i128str(__int128 v) {
    if (v == 0) return "0";
    const bool neg = v < 0;
    unsigned __int128 u = neg ? (static_cast<unsigned __int128>(-(v + 1)) + 1)
                              : static_cast<unsigned __int128>(v);
    char buf[64];
    int p = 63;
    buf[p] = '\0';
    do {
        buf[--p] = static_cast<char>('0' + u % 10);
        u /= 10;
    } while (u);
    std::string s(buf + p);
    if (neg) s = "-" + s;
    return s;
}

// ---------------------------------------------------------------------------
// 1. 构造边界
// ---------------------------------------------------------------------------
static void test_construction() {
    Int a0;
    CHECK_INT_EQ(a0, 0);
    CHECK(!static_cast<bool>(a0));
    CHECK_STR_EQ(a0.to_string(), "0");

    CHECK_INT_EQ(Int(0LL), 0);
    CHECK_INT_EQ(Int(1LL), 1);
    CHECK_INT_EQ(Int(-1LL), -1);
    CHECK_INT_EQ(Int(9223372036854775807LL), "9223372036854775807");
    CHECK_INT_EQ(Int(-9223372036854775807LL - 1), "-9223372036854775808");
    CHECK_LL_EQ(Int(LLONG_MAX).toLongLong(), LLONG_MAX);
    CHECK_LL_EQ(Int(LLONG_MIN).toLongLong(), LLONG_MIN);

    CHECK_INT_EQ(Int("0"), 0);
    CHECK_INT_EQ(Int("+0"), 0);
    CHECK_INT_EQ(Int("-0"), 0);
    CHECK_INT_EQ(Int("000"), 0);
    CHECK_INT_EQ(Int("-0000"), 0);
    CHECK_INT_EQ(Int("+42"), 42);
    CHECK_INT_EQ(Int("-42"), -42);
    CHECK_INT_EQ(Int("000123"), 123);
    CHECK_INT_EQ(Int("-000123"), -123);

    // 小数截断（历史行为）
    CHECK_INT_EQ(Int("3.14"), 3);
    CHECK_INT_EQ(Int("1."), 1);
    CHECK_INT_EQ(Int("-3.99"), -3);
    CHECK_INT_EQ(Int("+7.99"), 7);
    CHECK_INT_EQ(Int("0.999"), 0);

    // 超长 / 基 2^32 边界
    CHECK_INT_EQ(Int(std::string(1000, '9')), pow(Int(10), 1000) - 1);
    CHECK_INT_EQ(Int("1" + std::string(100, '0')), pow(Int(10), 100));
    CHECK_INT_EQ(Int("4294967296"), "4294967296");            // 2^32
    CHECK_INT_EQ(Int("4294967295"), "4294967295");            // 2^32 - 1
    CHECK_INT_EQ(Int("18446744073709551616"), "18446744073709551616"); // 2^64

    // 非法输入
    CHECK_THROW(Int(""), std::invalid_argument);
    CHECK_THROW(Int("+"), std::invalid_argument);
    CHECK_THROW(Int("-"), std::invalid_argument);
    CHECK_THROW(Int("."), std::invalid_argument);
    CHECK_THROW(Int("+."), std::invalid_argument);
    CHECK_THROW(Int("-."), std::invalid_argument);
    CHECK_THROW(Int(".5"), std::invalid_argument);
    CHECK_THROW(Int("1.2.3"), std::invalid_argument);
    CHECK_THROW(Int("1.2.3.4"), std::invalid_argument);
    CHECK_THROW(Int("abc"), std::invalid_argument);
    CHECK_THROW(Int("1a"), std::invalid_argument);
    CHECK_THROW(Int("a1"), std::invalid_argument);
    CHECK_THROW(Int("--1"), std::invalid_argument);
    CHECK_THROW(Int("++1"), std::invalid_argument);
    CHECK_THROW(Int("1-2"), std::invalid_argument);
    CHECK_THROW(Int("12 3"), std::invalid_argument);
    CHECK_THROW(Int("0x10"), std::invalid_argument);
    CHECK_THROW(Int("1e5"), std::invalid_argument);

    std::printf("[ok] test_construction\n");
}

// ---------------------------------------------------------------------------
// 2. 四则运算已知值（除法为 C++ 向零截断语义）
// ---------------------------------------------------------------------------
static void test_arith_known() {
    CHECK_INT_EQ(Int(5) + Int(3), 8);
    CHECK_INT_EQ(Int(5) - Int(3), 2);
    CHECK_INT_EQ(Int(3) - Int(5), -2);
    CHECK_INT_EQ(Int(-5) + Int(3), -2);
    CHECK_INT_EQ(Int(-5) - Int(3), -8);
    CHECK_INT_EQ(Int(-5) + Int(-3), -8);
    CHECK_INT_EQ(Int(5) * Int(3), 15);
    CHECK_INT_EQ(Int(5) * Int(-3), -15);
    CHECK_INT_EQ(Int(-5) * Int(-3), 15);
    CHECK_INT_EQ(Int(0) * Int(5), 0);
    CHECK_INT_EQ(Int(-5) * Int(0), 0);

    // C++ trunc 除法黄金值
    CHECK_INT_EQ(Int(7) / Int(2), 3);
    CHECK_INT_EQ(Int(-7) / Int(2), -3);
    CHECK_INT_EQ(Int(7) / Int(-2), -3);
    CHECK_INT_EQ(Int(-7) / Int(-2), 3);
    CHECK_INT_EQ(Int(7) % Int(2), 1);
    CHECK_INT_EQ(Int(-7) % Int(2), -1);
    CHECK_INT_EQ(Int(7) % Int(-2), 1);
    CHECK_INT_EQ(Int(-7) % Int(-2), -1);
    CHECK_INT_EQ(Int(-5) % Int(3), -2);
    CHECK_INT_EQ(Int(100) / Int(-7), -14);
    CHECK_INT_EQ(Int(100) % Int(-7), 2);

    // Python floor 语义显式接口
    CHECK_INT_EQ(floorDiv(Int(-7), Int(2)), -4);
    CHECK_INT_EQ(floorDiv(Int(7), Int(-2)), -4);
    CHECK_INT_EQ(floorDiv(Int(-7), Int(-2)), 3);
    CHECK_INT_EQ(floorMod(Int(-7), Int(2)), 1);
    CHECK_INT_EQ(floorMod(Int(7), Int(-2)), -1);
    CHECK_INT_EQ(floorMod(Int(-7), Int(-2)), -1);
    CHECK_INT_EQ(floorDiv(Int(-5), Int(3)), -2);
    CHECK_INT_EQ(floorMod(Int(-5), Int(3)), 1);

    // 大数黄金值（python 生成）
    CHECK_INT_EQ(Int("1234567890123456789012345678901234567890")
                 * Int("987654321987654321987654321"),
                 "1219326312467611633592440164485596706448437738013609205901126352690");
    CHECK_INT_EQ(Int("1234567890123456789012345678901234567890")
                 + Int("987654321987654321987654321"),
                 "1234567890124444443334333333223222222211");
    CHECK_INT_EQ(Int("1234567890123456789012345678901234567890")
                 - Int("987654321987654321987654321"),
                 "1234567890122469134690358024579246913569");
    CHECK_INT_EQ(Int("1234567890123456789012345678901234567890")
                 / Int("987654321987654321987654321"),
                 "1249999987484");
    CHECK_INT_EQ(Int("1234567890123456789012345678901234567890")
                 % Int("987654321987654321987654321"),
                 "370380525259271648716049526");
    CHECK_INT_EQ((Int("1234567890123456789012345678901234567890")
                  + Int("987654321987654321987654321"))
                 * (Int("1234567890123456789012345678901234567890")
                    - Int("987654321987654321987654321")),
                 "1524157875323883675049534180795608453607373949437278877952262349796735229081059");
    CHECK_INT_EQ(pow(Int(10), 40) - 1, "9999999999999999999999999999999999999999");
    CHECK_INT_EQ((pow(Int(10), 40) - 1) * (pow(Int(10), 40) - 1),
                 "99999999999999999999999999999999999999980000000000000000000000000000000000000001");
    CHECK_INT_EQ(Int(999999999999LL) * Int(999999999999LL), "999999999998000000000001");
    CHECK_INT_EQ(Int(123456789) * Int(123456789), "15241578750190521");

    std::printf("[ok] test_arith_known\n");
}

// ---------------------------------------------------------------------------
// 3. 除零异常
// ---------------------------------------------------------------------------
static void test_divzero() {
    CHECK_THROW(Int(1) / Int(0), std::domain_error);
    CHECK_THROW(Int(-1) / Int(0), std::domain_error);
    CHECK_THROW(Int(1) % Int(0), std::domain_error);
    CHECK_THROW(floorDiv(Int(1), Int(0)), std::domain_error);
    CHECK_THROW(floorMod(Int(1), Int(0)), std::domain_error);
    CHECK_THROW(truncDiv(Int(1), Int(0)), std::domain_error);
    CHECK_THROW(Int::divide_prec(Int(1), Int(0), 2), std::domain_error);
    CHECK_INT_EQ(Int(0) / Int(5), 0);
    CHECK_INT_EQ(Int(0) % Int(5), 0);
    CHECK_INT_EQ(Int(0) / Int(-7), 0);
    CHECK_INT_EQ(Int(0) % Int(-7), 0);
    std::printf("[ok] test_divzero\n");
}

// ---------------------------------------------------------------------------
// 4. trunc 与 floor 语义对比 + 余数恒等式
// ---------------------------------------------------------------------------
static void test_trunc_floor_semantics() {
    static const long long vals[] = { -7LL, -2LL, -1LL, 1LL, 2LL, 7LL, 100LL };
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); ++i) {
        for (size_t j = 0; j < sizeof(vals) / sizeof(vals[0]); ++j) {
            const long long av = vals[i], bv = vals[j];
            if (bv == 0) continue;
            const Int a(av), b(bv);
            // C++ trunc：operator/、% 与 truncDiv/truncMod 一致
            CHECK_INT_EQ(a / b, truncDiv(a, b));
            CHECK_INT_EQ(a % b, truncMod(a, b));
            // Python floor 显式接口
            CHECK_INT_EQ(floorDiv(a, b), (a / b) - (truncMod(a, b) != 0 && (av < 0) != (bv < 0) ? 1 : 0));
            // 恒等式 a = q*b + r（两种语义都成立）
            CHECK_INT_EQ((a / b) * b + (a % b), a);
            CHECK_INT_EQ(floorDiv(a, b) * b + floorMod(a, b), a);
            // trunc 余数：|r| < |b|，符号随被除数（非零时）
            const Int tr = truncMod(a, b);
            CHECK(abs(tr) < abs(b));
            if (!(tr == Int(0))) CHECK((tr > Int(0)) == (a > Int(0)));
            // floor 余数符号随除数
            const Int fr = floorMod(a, b);
            CHECK(abs(fr) < abs(b));
            if (bv > 0) { CHECK(Int(0) <= fr); CHECK(fr < b); }
            else        { CHECK(b < fr);        CHECK(fr <= Int(0)); }
        }
    }
    std::printf("[ok] test_trunc_floor_semantics\n");
}

// ---------------------------------------------------------------------------
// 5. 比较全矩阵
// ---------------------------------------------------------------------------
static void test_compare_matrix() {
    static const char* vals[] = {
        "-999999999999999999999999999999",
        "-12345678901234567890",
        "-4294967296", "-5", "-1", "0", "1", "5",
        "4294967295", "12345678901234567890",
        "999999999999999999999999999999"
    };
    const int n = sizeof(vals) / sizeof(vals[0]);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            const Int a(vals[i]), b(vals[j]);
            const bool lt = i < j, eq = i == j, gt = i > j;
            CHECK((a == b) == eq);
            CHECK((a != b) == !eq);
            CHECK((a < b) == lt);
            CHECK((a > b) == gt);
            CHECK((a <= b) == (lt || eq));
            CHECK((a >= b) == (gt || eq));
            CHECK((a < b) == (b > a));
            CHECK((a <= b) == (b >= a));
        }
    }
    CHECK(Int(5) < 7);
    CHECK(Int(-5) < 1);
    CHECK(Int(5) == 5);
    CHECK(Int(-3) >= -4);
    CHECK(Int(0) != 1);
    std::printf("[ok] test_compare_matrix\n");
}

// ---------------------------------------------------------------------------
// 6. 复合赋值 / 自增减 / 一元
// ---------------------------------------------------------------------------
static void test_compound() {
    Int x = 10;
    x += 5;          CHECK_INT_EQ(x, 15);
    x -= 20;         CHECK_INT_EQ(x, -5);
    x *= 3;          CHECK_INT_EQ(x, -15);
    x /= 4;          CHECK_INT_EQ(x, -3);   // trunc(-15/4) = -3
    x %= 3;          CHECK_INT_EQ(x, 0);    // -3 % 3 = 0
    x = -123;
    x %= 7;          CHECK_INT_EQ(x, -4);   // -123 % 7 = -4（trunc）
    x = 100;
    x >>= 3;         CHECK_INT_EQ(x, 12);
    x <<= 2;         CHECK_INT_EQ(x, 48);
    x = 0x0F0F0F0Fu;
    x &= 0x00FF00FFu; CHECK_INT_EQ(x, 0x000F000Fu);
    x |= 0xF0000000u; CHECK_INT_EQ(x, 0xF00F000Fu);
    x ^= 0xFFFFFFFFu; CHECK_INT_EQ(x, 0x0FF0FFF0u);
    x = 5;
    x &= Int(-3);    CHECK_INT_EQ(x, 5);    // 5 & -3 == 5
    x ^= Int(-8);    CHECK_INT_EQ(x, -3);    // 5 ^ -8 == -3

    Int y = 5;
    CHECK_INT_EQ(++y, 6);
    CHECK_INT_EQ(y++, 6);
    CHECK_INT_EQ(y, 7);
    CHECK_INT_EQ(--y, 6);
    CHECK_INT_EQ(y--, 6);
    CHECK_INT_EQ(y, 5);
    Int z = -1;
    CHECK_INT_EQ(--z, -2);
    CHECK_INT_EQ(z--, -2);
    CHECK_INT_EQ(z, -3);

    Int p = -42;
    CHECK_INT_EQ(+p, -42);
    CHECK_INT_EQ(-p, 42);
    CHECK_INT_EQ(-Int(0), 0);
    CHECK_INT_EQ(-Int(-7), 7);
    CHECK_INT_EQ(Int(0) - Int(0), 0);

    Int s1 = 123, s2 = -456;
    s1.swap(s2);
    CHECK_INT_EQ(s1, -456);
    CHECK_INT_EQ(s2, 123);
    std::swap(s1, s2);
    CHECK_INT_EQ(s1, 123);
    CHECK_INT_EQ(s2, -456);
    std::printf("[ok] test_compound\n");
}

// ---------------------------------------------------------------------------
// 7. 位运算已知值（含负数补码，黄金值 python 生成）
// ---------------------------------------------------------------------------
static void test_bitwise() {
    // ~a == -a - 1
    CHECK_INT_EQ(~Int(5), -6);
    CHECK_INT_EQ(~Int(-5), 4);
    CHECK_INT_EQ(~Int(0), -1);
    CHECK_INT_EQ(~Int(1), -2);
    CHECK_INT_EQ(~Int(-1), 0);
    CHECK_INT_EQ(~Int("12345678901234567890"), "-12345678901234567891");
    CHECK_INT_EQ(~Int("-12345678901234567890"), "12345678901234567889");

    // & | ^ 黄金值（python 无限精度补码）
    CHECK_INT_EQ(Int(-5) & Int(3), 3);
    CHECK_INT_EQ(Int(-5) | Int(3), -5);
    CHECK_INT_EQ(Int(-5) ^ Int(3), -8);
    CHECK_INT_EQ(Int(5) & Int(-3), 5);
    CHECK_INT_EQ(Int(5) | Int(-3), -3);
    CHECK_INT_EQ(Int(5) ^ Int(-3), -8);
    CHECK_INT_EQ(Int(-5) & Int(-3), -7);
    CHECK_INT_EQ(Int(-5) | Int(-3), -1);
    CHECK_INT_EQ(Int(-5) ^ Int(-3), 6);
    CHECK_INT_EQ(Int(5) & Int(3), 1);
    CHECK_INT_EQ(Int(5) | Int(3), 7);
    CHECK_INT_EQ(Int(5) ^ Int(3), 6);
    CHECK_INT_EQ(Int(-1) & Int(7), 7);
    CHECK_INT_EQ(Int(-1) | Int(7), -1);
    CHECK_INT_EQ(Int(-1) ^ Int(7), -8);
    CHECK_INT_EQ(Int(0) & Int(-6), 0);
    CHECK_INT_EQ(Int(0) | Int(-6), -6);
    CHECK_INT_EQ(Int(0) ^ Int(-6), -6);
    CHECK_INT_EQ(Int(-2) & Int(-2), -2);
    CHECK_INT_EQ(Int(-2) ^ Int(-2), 0);
    CHECK_INT_EQ(Int(-8) & Int(3), 0);
    CHECK_INT_EQ(Int(-8) | Int(3), -5);
    CHECK_INT_EQ(Int(-8) ^ Int(3), -5);

    // 大数
    CHECK_INT_EQ(Int(123456789) & Int(-987654321), 83985669);
    CHECK_INT_EQ(Int(123456789) | Int(-987654321), -948183201);
    CHECK_INT_EQ(Int(123456789) ^ Int(-987654321), -1032168870);
    CHECK_INT_EQ(Int("-12345678901234567890") & Int(987654321), 281042976);
    CHECK_INT_EQ(Int("-12345678901234567890") ^ Int(987654321), "-12345678900808999521");
    CHECK_INT_EQ(Int(1) << 64 & Int(-1), "18446744073709551616");  // 2^64 & -1 == 2^64
    CHECK_INT_EQ((Int(1) << 64) | Int(-3), -3);
    CHECK_INT_EQ(Int("4294967295") & Int("4294967295"), "4294967295");

    // 幂等 / 吸收恒等式
    CHECK_INT_EQ(Int(7) | Int(7), 7);
    CHECK_INT_EQ(Int(7) & Int(7), 7);
    CHECK_INT_EQ(Int(7) ^ Int(7), 0);
    CHECK_INT_EQ(Int(7) | Int(0), 7);
    CHECK_INT_EQ(Int(7) & Int(-1), 7);

    std::printf("[ok] test_bitwise\n");
}

// ---------------------------------------------------------------------------
// 8. 移位（含负数算术右移）
// ---------------------------------------------------------------------------
static void test_shift() {
    // 左移：a << n == a * 2^n
    CHECK_INT_EQ(Int(5) << 3, 40);
    CHECK_INT_EQ(Int(-5) << 2, -20);
    CHECK_INT_EQ(Int(1) << 40, "1099511627776");
    CHECK_INT_EQ(Int(-1) << 8, -256);
    CHECK_INT_EQ(Int(0) << 100, 0);
    CHECK_INT_EQ(Int(1) << 0, 1);
    CHECK_INT_EQ(Int(7) << 33, "60129542144");       // 跨 limb 移位
    CHECK_INT_EQ(Int(1) << 64, "18446744073709551616"); // 2 limb 边界
    CHECK_INT_EQ(Int(-3) << 65, "-110680464442257309696"); // -3 * 2^65
    CHECK_THROW(Int(1) << -1, std::invalid_argument);
    CHECK_THROW(Int(1) >> -1, std::invalid_argument);

    // 算术右移：a >> n == floor(a / 2^n)
    CHECK_INT_EQ(Int(7) >> 1, 3);
    CHECK_INT_EQ(Int(-7) >> 1, -4);
    CHECK_INT_EQ(Int(-8) >> 1, -4);
    CHECK_INT_EQ(Int(100) >> 3, 12);
    CHECK_INT_EQ(Int(-1) >> 10, -1);
    CHECK_INT_EQ(Int(1) >> 100, 0);
    CHECK_INT_EQ(Int(-5) >> 100, -1);
    CHECK_INT_EQ(Int(123456789) >> 5, 3858024);
    CHECK_INT_EQ(Int(-123456789) >> 5, -3858025);
    CHECK_INT_EQ(Int(-3) >> 1, -2);
    CHECK_INT_EQ(Int(-3) >> 2, -1);
    CHECK_INT_EQ(Int("-12345678901234567890") >> 20, "-11773756886706");

    // 恒等式
    CHECK_INT_EQ(Int(-7) >> 3, floorDiv(Int(-7), 8));
    CHECK_INT_EQ(Int(123456789) >> 3, floorDiv(Int(123456789), 8));
    CHECK_INT_EQ(Int(-1) >> 1, -1);
    std::printf("[ok] test_shift\n");
}

// ---------------------------------------------------------------------------
// 9. gcd / lcm / pow / sqrt
// ---------------------------------------------------------------------------
static void test_math() {
    CHECK_INT_EQ(gcd(Int(48), Int(18)), 6);
    CHECK_INT_EQ(gcd(Int(-48), Int(18)), 6);
    CHECK_INT_EQ(gcd(Int(0), Int(5)), 5);
    CHECK_INT_EQ(gcd(Int(0), Int(0)), 0);
    CHECK_INT_EQ(gcd(Int("123456789012345678901234567890"), Int("987654321987654321")), 819);
    CHECK_INT_EQ(gcd(pow(Int(2), 61) - 1, pow(Int(2), 31) - 1), 1);

    CHECK_INT_EQ(lcm(Int(4), Int(6)), 12);
    CHECK_INT_EQ(lcm(Int(0), Int(5)), 0);
    CHECK_INT_EQ(lcm(Int(123456789), Int(987654321)), "13548070123626141");

    CHECK_INT_EQ(pow(Int(2), 10), 1024);
    CHECK_INT_EQ(pow(Int(2), 0), 1);
    CHECK_INT_EQ(pow(Int(0), 5), 0);
    CHECK_INT_EQ(pow(Int(-2), 3), -8);
    CHECK_INT_EQ(pow(Int(-2), 4), 16);
    CHECK_INT_EQ(pow(Int(2), 100), "1267650600228229401496703205376");
    CHECK_INT_EQ(pow(Int(3), 50), "717897987691852588770249");
    CHECK_INT_EQ(pow(Int(123456789), 10),
                 "822526259147102579504761143661535547764137892295514168093701699676416207799736601");

    CHECK_INT_EQ(sqrt(Int(0)), 0);
    CHECK_INT_EQ(sqrt(Int(1)), 1);
    CHECK_INT_EQ(sqrt(Int(2)), 1);
    CHECK_INT_EQ(sqrt(Int(4)), 2);
    CHECK_INT_EQ(sqrt(Int("99999999999999999999")), 9999999999LL);
    CHECK_INT_EQ(sqrt(pow(Int(10), 80)), pow(Int(10), 40));
    CHECK_INT_EQ(sqrt(Int("1234567890123456789012345678901234567890")), "35136418288201442531");
    CHECK_THROW(sqrt(Int(-1)), std::domain_error);
    std::printf("[ok] test_math\n");
}

// ---------------------------------------------------------------------------
// 10. 数论原语：powMod / Miller-Rabin / 随机数
// ---------------------------------------------------------------------------
static void test_number_theory() {
    // powMod 黄金值（python）
    CHECK_INT_EQ(powMod(Int(123456789), Int(987654321), Int(1000000007)), 652541198);
    CHECK_INT_EQ(powMod(Int(2), Int(1000), Int(1000000007)), 688423210);
    CHECK_INT_EQ(powMod(Int(999999999999LL), Int(123456789), Int(1000000000)), 999999999);
    CHECK_INT_EQ(powMod(Int(3), Int(50), Int(97)), 9);
    CHECK_INT_EQ(powMod(Int(-5), Int(3), Int(7)), 1);   // (-5)^3 mod 7 = -125 mod 7 = 1
    CHECK_INT_EQ(powMod(Int(-5), Int(4), Int(7)), 2);
    CHECK_INT_EQ(powMod(Int("12345678901234567890"), Int(123456789), Int(999999999989LL)),
                 "143638611784");
    CHECK_INT_EQ(powMod(Int(2), Int(61), pow(Int(2), 61) - 1), 1);   // 费马小定理
    CHECK_INT_EQ(powMod(Int(10), Int(1000), pow(Int(2), 127) - 1),
                 "108653724645930181973489759944715260238");
    // 边界
    CHECK_INT_EQ(powMod(Int(7), Int(0), Int(100)), 1);
    CHECK_INT_EQ(powMod(Int(0), Int(0), Int(100)), 1);
    CHECK_INT_EQ(powMod(Int(5), Int(3), Int(1)), 0);
    CHECK_THROW(powMod(Int(2), Int(3), Int(0)), std::domain_error);
    CHECK_THROW(powMod(Int(2), Int(-1), Int(5)), std::domain_error);
    // 小值：powMod == floorMod(pow, m)（powMod 返回非负余数，与 Python 一致）
    for (long long base = -9; base <= 9; ++base)
        for (int e = 0; e <= 8; ++e)
            for (int m = 2; m <= 30; ++m) {
                const Int r = pow(base, static_cast<unsigned long long>(e));
                CHECK_INT_EQ(powMod(Int(base), Int(e), Int(m)), floorMod(r, Int(m)));
            }

    // Miller-Rabin：已知素数
    CHECK(Int(2).isProbablePrime(4));
    CHECK(Int(3).isProbablePrime(4));
    CHECK(Int(97).isProbablePrime(4));
    CHECK(Int("2305843009213693951").isProbablePrime(4));        // 2^61-1
    CHECK(Int("170141183460469231731687303715884105727").isProbablePrime(4)); // 2^127-1
    CHECK(Int("618970019642690137449562111").isProbablePrime(4)); // 2^89-1
    CHECK(Int("1000000000000000009").isProbablePrime(4));         // 10^18+9
    CHECK(Int(1000000007).isProbablePrime(4));
    CHECK(Int(9223372036854775783LL).isProbablePrime(4));
    // 已知合数
    CHECK(!Int(1).isProbablePrime(4));
    CHECK(!Int(0).isProbablePrime(4));
    CHECK(!Int(-5).isProbablePrime(4));
    CHECK(!Int(4).isProbablePrime(4));
    CHECK(!Int(9).isProbablePrime(4));
    CHECK(!Int(25).isProbablePrime(4));
    CHECK(!Int("2305843009213693953").isProbablePrime(4));        // 2^61-1+2
    CHECK(!Int("1000000000000000011").isProbablePrime(4));        // 10^18+9+2
    CHECK(!Int(pow(Int(2), 127) - 2).isProbablePrime(4));         // 偶数
    CHECK(!Int(Int(1000000007) * Int(1000000009)).isProbablePrime(4));

    // randomBits
    {
        const Int r = randomBits(200);
        CHECK(r >= Int(0));
        CHECK(r < (Int(1) << 200));
        CHECK_INT_EQ(randomBits(0), 0);
        const Int r2 = randomBits(64);
        CHECK(r2 >= Int(0));
        CHECK(r2 < (Int(1) << 64));
        CHECK_THROW(randomBits(-1), std::invalid_argument);
    }
    // randomBelow
    {
        CHECK_INT_EQ(randomBelow(Int(1)), 0);
        CHECK_THROW(randomBelow(Int(0)), std::invalid_argument);
        CHECK_THROW(randomBelow(Int(-5)), std::invalid_argument);
        const Int lim = Int(1) << 100;
        for (int i = 0; i < 200; ++i) {
            const Int r = randomBelow(lim);
            CHECK(r >= Int(0));
            CHECK(r < lim);
        }
        // 统计：randomBelow(1000) 均值应在 [400, 600] 且覆盖多个值
        long long sum = 0;
        bool diverse = false;
        int first = -1;
        for (int i = 0; i < 20000; ++i) {
            const int v = randomBelow(Int(1000)).toLongLong();
            sum += v;
            if (first < 0) first = v;
            else if (v != first) diverse = true;
        }
        const double mean = static_cast<double>(sum) / 20000.0;
        CHECK(mean > 400.0 && mean < 600.0);
        CHECK(diverse);
    }
    std::printf("[ok] test_number_theory\n");
}

// ---------------------------------------------------------------------------
// 11. 大数黄金值：2^1000、100!、F(1000)
// ---------------------------------------------------------------------------
static void test_bignum_golden() {
    CHECK_INT_EQ(pow(Int(2), 1000),
        "1071508607186267320948425049060001810561404811705533607443750388370351051124936"
        "1224931983788156958581275946729175531468251871452856923140435984577574698574803"
        "9345677748242309854210746050623711418779541821530464749835819412673987675591655"
        "43946077062914571196477686542167660429831652624386837205668069376");
    {
        Int f = 1;
        for (int i = 2; i <= 100; ++i) f = f * i;
        CHECK_INT_EQ(f,
            "9332621544394415268169923885626670049071596826438162146859296389521759999322991"
            "5608941463976156518286253697920827223758251185210916864000000000000000000000000");
    }
    {
        Int f0 = 0, f1 = 1;
        for (int i = 2; i <= 1000; ++i) { const Int t = f0 + f1; f0 = f1; f1 = t; }
        CHECK_INT_EQ(f1,
            "4346655768693745643568852767504062580256466051737178040248172908953655541794905"
            "1890403879840079255169295922593080322634775209689623239873322471161642996440906"
            "533187938298969649928516003704476137795166849228875");
    }
    CHECK_INT_EQ(pow(Int(2), 64), "18446744073709551616");
    CHECK_INT_EQ(pow(Int(2), 64) - 1, "18446744073709551615");
    std::printf("[ok] test_bignum_golden\n");
}

// ---------------------------------------------------------------------------
// 12. 转换：toLongLong / toDouble / fromDouble / 流 I/O
// ---------------------------------------------------------------------------
static void test_conversion() {
    CHECK_LL_EQ(Int(0).toLongLong(), 0);
    CHECK_LL_EQ(Int(12345).toLongLong(), 12345);
    CHECK_LL_EQ(Int(-12345).toLongLong(), -12345);
    CHECK_LL_EQ(Int("9223372036854775806").toLongLong(), 9223372036854775806LL);
    CHECK_LL_EQ(Int("9223372036854775807").toLongLong(), LLONG_MAX);
    CHECK_LL_EQ(Int("-9223372036854775808").toLongLong(), LLONG_MIN);
    CHECK_LL_EQ(Int("-9223372036854775807").toLongLong(), -9223372036854775807LL);
    CHECK_THROW(Int("9223372036854775808").toLongLong(), std::overflow_error);
    CHECK_THROW(Int("-9223372036854775809").toLongLong(), std::overflow_error);
    CHECK_THROW(Int(pow(Int(2), 100)).toLongLong(), std::overflow_error);
    CHECK_THROW(Int("-123456789012345678901234567890").toLongLong(), std::overflow_error);

    CHECK(Int(0).toDouble() == 0.0);
    CHECK(Int(12345).toDouble() == 12345.0);
    CHECK(Int(-12345).toDouble() == -12345.0);
    CHECK(Int("-987654321").toDouble() == -987654321.0);
    CHECK(Int(4294967296LL).toDouble() == 4294967296.0);
    CHECK(Int(123456789123456789LL).toDouble() > 1.2345678912345e17);
    CHECK(Int(123456789123456789LL).toDouble() < 1.2345678912347e17);
    {
        const double dd = pow(Int(10), 30).toDouble();
        CHECK(std::fabs(dd - 1e30) < 1e18);
    }

    CHECK_INT_EQ(Int::fromDouble(0.0), 0);
    CHECK_INT_EQ(Int::fromDouble(-0.0), 0);
    CHECK_INT_EQ(Int::fromDouble(3.0), 3);
    CHECK_INT_EQ(Int::fromDouble(-3.0), -3);
    CHECK_INT_EQ(Int::fromDouble(3.99), 3);
    CHECK_INT_EQ(Int::fromDouble(-3.7), -3);            // trunc：-3（修复负数 bug）
    CHECK_INT_EQ(Int::fromDouble(123456.789), 123456);
    CHECK_INT_EQ(Int::fromDouble(-123456.789), -123456);
    CHECK_INT_EQ(Int::fromDouble(1e15), "1000000000000000");
    CHECK_INT_EQ(Int::fromDouble(-1e15), "-1000000000000000");
    CHECK_INT_EQ(Int::fromDouble(4611686018427387904.0), "4611686018427387904"); // 2^62
    CHECK_THROW(Int::fromDouble(9223372036854775808.0), std::overflow_error);
    CHECK_THROW(Int::fromDouble(-9223372036854775808.0), std::overflow_error);
    CHECK_THROW(Int::fromDouble(1.0 / 0.0), std::invalid_argument);
    CHECK_THROW(Int::fromDouble(-1.0 / 0.0), std::invalid_argument);

    {
        std::ostringstream os;
        os << Int("-12345678901234567890");
        CHECK_STR_EQ(os.str(), "-12345678901234567890");
    }
    {
        std::ostringstream os;
        os << Int(0) << " " << Int(-0) << " " << Int(42);
        CHECK_STR_EQ(os.str(), "0 0 42");
    }
    {
        std::istringstream is("-987654321987654321");
        Int v;
        is >> v;
        CHECK(!is.fail());
        CHECK_INT_EQ(v, "-987654321987654321");
    }
    {
        std::istringstream is("+12345 67890");
        Int v1, v2;
        is >> v1 >> v2;
        CHECK_INT_EQ(v1, 12345);
        CHECK_INT_EQ(v2, 67890);
    }
    {
        std::istringstream is("1.2.3");
        Int v = 99;
        is >> v;
        CHECK(is.fail());
        CHECK_INT_EQ(v, 99);
    }
    std::printf("[ok] test_conversion\n");
}

// ---------------------------------------------------------------------------
// 13. divide_prec（负数负号 + 小数部分）
// ---------------------------------------------------------------------------
static void test_divide_prec() {
    CHECK_STR_EQ(Int::divide_prec(Int(5), Int(2), 2), "2.50");
    CHECK_STR_EQ(Int::divide_prec(Int(-5), Int(2), 2), "-2.50");
    CHECK_STR_EQ(Int::divide_prec(Int(5), Int(-2), 2), "-2.50");
    CHECK_STR_EQ(Int::divide_prec(Int(-5), Int(-2), 2), "2.50");
    CHECK_STR_EQ(Int::divide_prec(Int(1), Int(3), 10), "0.3333333333");
    CHECK_STR_EQ(Int::divide_prec(Int(-1), Int(3), 10), "-0.3333333333");
    CHECK_STR_EQ(Int::divide_prec(Int(1), Int(-3), 10), "-0.3333333333");
    CHECK_STR_EQ(Int::divide_prec(Int(-1), Int(-3), 10), "0.3333333333");
    CHECK_STR_EQ(Int::divide_prec(Int(355), Int(113), 40),
                 "3.1415929203539823008849557522123893805309");
    CHECK_STR_EQ(Int::divide_prec(Int(-355), Int(113), 40),
                 "-3.1415929203539823008849557522123893805309");
    CHECK_STR_EQ(Int::divide_prec(Int(1), Int(7), 30), "0.142857142857142857142857142857");
    CHECK_STR_EQ(Int::divide_prec(Int(10), Int(4), 3), "2.500");
    CHECK_STR_EQ(Int::divide_prec(Int(-10), Int(4), 3), "-2.500");
    CHECK_STR_EQ(Int::divide_prec(Int(100), Int(-7), 6), "-14.285714");
    CHECK_STR_EQ(Int::divide_prec(Int(1), Int(1), 5), "1.00000");
    CHECK_STR_EQ(Int::divide_prec(Int(0), Int(5), 5), "0.00000");
    CHECK_STR_EQ(Int::divide_prec(Int(-2), Int(8), 5), "-0.25000");
    CHECK_STR_EQ(Int::divide_prec(Int("123456789012345678901234567890"), Int("-9876543210987654321"), 8),
                 "-12499999886.09375000");
    CHECK_STR_EQ(Int::divide_prec(Int(-5), Int(2), 0), "-2");
    CHECK_THROW(Int::divide_prec(Int(1), Int(2), -1), std::invalid_argument);
    std::printf("[ok] test_divide_prec\n");
}

// ---------------------------------------------------------------------------
// 14. __int128 随机对拍（10 万组：+ - * / % << >> & | ^，含负数）
// ---------------------------------------------------------------------------
static void test_random_int128() {
    std::mt19937_64 rng(20260828ULL);
    const long long HALF = (1LL << 61);
    long long cntDiv = 0;
    for (long long iter = 0; iter < 100000; ++iter) {
        const long long av = static_cast<long long>((rng() >> 2) % (1ULL << 62)) - HALF;
        const long long bv = static_cast<long long>((rng() >> 2) % (1ULL << 62)) - HALF;
        const int sh = static_cast<int>(rng() % 62);
        const Int a(av), b(bv);
        const __int128 ax = av, bx = bv;

        // + - *（int128 精确，|av*bv| <= 2^122 < 2^127）
        CHECK_STR_EQ((a + b).to_string(), i128str(ax + bx));
        CHECK_STR_EQ((a - b).to_string(), i128str(ax - bx));
        CHECK_STR_EQ((a * b).to_string(), i128str(ax * bx));

        // 位运算 / 移位（__int128 与 Int 均为补码语义，可直接对拍）
        CHECK_STR_EQ((a & b).to_string(), i128str(ax & bx));
        CHECK_STR_EQ((a | b).to_string(), i128str(ax | bx));
        CHECK_STR_EQ((a ^ b).to_string(), i128str(ax ^ bx));
        CHECK_STR_EQ((a << sh).to_string(), i128str(ax << sh));
        CHECK_STR_EQ((a >> sh).to_string(), i128str(ax >> sh));   // 算术右移

        if (bv != 0) {
            // operator/、% 为 C++ trunc，与 int128 直接对拍
            CHECK_STR_EQ((a / b).to_string(), i128str(ax / bx));
            CHECK_STR_EQ((a % b).to_string(), i128str(ax % bx));
            // floor 语义由 int128 trunc 推导
            const __int128 qt = ax / bx, rt = ax % bx;
            const bool adjust = (rt != 0 && ((ax < 0) != (bx < 0)));
            CHECK_STR_EQ(floorDiv(a, b).to_string(), i128str(adjust ? qt - 1 : qt));
            CHECK_STR_EQ(floorMod(a, b).to_string(), i128str(adjust ? rt + bx : rt));
            ++cntDiv;
        }
    }
    CHECK(cntDiv > 90000);
    std::printf("[ok] test_random_int128 (%lld div cases, 100k loops)\n", cntDiv);
}

// ---------------------------------------------------------------------------
// 15. 大数恒等式自验
// ---------------------------------------------------------------------------
static std::string randomDecimal(std::mt19937_64& rng, size_t len) {
    std::string s;
    s.reserve(len);
    s.push_back(static_cast<char>('1' + rng() % 9));
    for (size_t i = 1; i < len; ++i)
        s.push_back(static_cast<char>('0' + rng() % 10));
    if (rng() & 1) s = "-" + s;
    return s;
}

static void test_big_identities() {
    std::mt19937_64 rng(987654321ULL);
    for (int t = 0; t < 100; ++t) {
        const Int a(randomDecimal(rng, 20 + rng() % 280));
        const Int b(randomDecimal(rng, 20 + rng() % 280));
        if (b == Int(0)) continue;

        CHECK_INT_EQ((a * b) / b, a);                    // 整除恒等
        CHECK_INT_EQ((a + b) * (a - b), a * a - b * b);
        CHECK_INT_EQ(gcd(a, b), gcd(b, a % b));          // 欧几里得一步
        const Int q = a / b, r = a % b;
        CHECK_INT_EQ(q * b + r, a);                      // trunc 恒等式
        CHECK(abs(r) < abs(b));
        if (!(r == Int(0))) CHECK((r > Int(0)) == (a > Int(0)));
        const Int qf = floorDiv(a, b), rf = floorMod(a, b);
        CHECK_INT_EQ(qf * b + rf, a);                    // floor 恒等式
        if (b > Int(0)) { CHECK(Int(0) <= rf); CHECK(rf < b); }
        else            { CHECK(b < rf);        CHECK(rf <= Int(0)); }
        // sqrt：s^2 <= n < (s+1)^2
        {
            const Int s = sqrt(a * a);
            CHECK_INT_EQ(s, abs(a));
        }
        // pow 与朴素连乘一致
        {
            const int e = static_cast<int>(rng() % 12);
            Int naive = 1;
            for (int k = 0; k < e; ++k) naive = naive * a;
            CHECK_INT_EQ(pow(a, static_cast<unsigned long long>(e)), naive);
        }
        // powMod 与朴素模运算一致
        {
            const int e = static_cast<int>(rng() % 8);
            const Int m = abs(a) + 1;
            if (m > Int(0)) {
                Int naive = 1;
                for (int k = 0; k < e; ++k) naive = (naive * abs(a)) % m;
                CHECK_INT_EQ(powMod(abs(a), Int(e), m), naive);
            }
        }
        // 移位恒等式
        {
            const int sh = static_cast<int>(rng() % 40);
            CHECK_INT_EQ(a << sh, a * (Int(1) << sh));
            CHECK_INT_EQ(a >> sh, floorDiv(a, Int(1) << sh));
            CHECK_INT_EQ(~a, -a - 1);
            CHECK_INT_EQ((a & b) | (a & ~b), a);         // 分配律（补码域）
        }
    }
    CHECK_INT_EQ(lcm(Int("12345678901234567890"), Int("-9876543219876543210"))
                 * gcd(Int("12345678901234567890"), Int("-9876543219876543210")),
                 abs(Int("12345678901234567890") * Int("-9876543219876543210")));
    std::printf("[ok] test_big_identities\n");
}

// ---------------------------------------------------------------------------
// 17. Karatsuba 黄金值（输入 >64 limb，触发 >=2 层递归；乘积精确断言）
// ---------------------------------------------------------------------------
static void test_karatsuba_golden() {
    // 输入均为 1300/2000/1000 位十进制随机数（固定种子），>64 limb：
    // A,B > 2^4000（约 125 limb）、C > 2^6000、D > 2^3000，确保 Karatsuba 路径
    const Int A("660007062312205858983960275719677696802687316243180059334050751350758759957318835904987922371859"
        "394707741396091185858978756249648048029272228097031726595365380872954108047053904916724413686337"
        "597815642766381791484549826803012602652029388206845896149800435217253114162238964833695165854819"
        "552775101204626458434022078834828824315125114724874745837722019524534573890483000278844488626664"
        "018569958635018490969364136376522419670973382692378020758178414065455205322862252207606259979433"
        "026238549432004215836490959211500409692654036451246839478030897741668561196187377784216982922832"
        "750530783398185498682623254837440466760365126489667287494531068894290622416809429731055899562712"
        "399838834226989076226567776642634093346400939635107024725877224445308623213468125790864120671030"
        "930312828899384277229780028953379757553075582911084637756423943420908448481121279379795733124856"
        "422998227950090669748504324877045947918560777053775471536290646437826903759626522011541154365385"
        "221526741044287382363362007155425285725623242763038716246689409018419427356266494781756095542381"
        "253299192780860036409765690285975065149689394249758418552999319369313356801049477779004947484264"
        "035493729290492430819473996491042447386831646248620253191151441970295601949329676632621642885026"
        "1788833228337544128262153947679862184827976209");
    const Int B("258872615812460805021019316631162153702066120509821684659270372280346335817100914508555621145446"
        "155182079669453706581399168318822654939971993072728861716191413007192557543096634677323378578658"
        "419111161710170818900662469058433289898253942836996279911838302025423265161684037577338812670923"
        "186510640369275805029816279552084286145643402714516246033020982731640262839398430073517343907813"
        "299366216302580885033219030458754822531855757452822693504757665753346216830780091099060637523059"
        "585783853938983927021531407034074943537081642368457803361124961800032928123108888925206605946707"
        "244820116795136804273118883258354397885982026839149422156313571633762818035130105128629891528336"
        "304185355202237069405818342156178700468601154415088912588538546508895244137823185568148365960942"
        "837851380861019950246821580602590914942291765855697644635187271079705421267407033313690914509109"
        "524236597903262712182779892373147723341037343655557946404174138329216211094444347475970639096418"
        "666857313421661931163728503481226659169998769710427589001444384332305121236461806972731462119409"
        "688812339710415002624054082565597899142184819314576602886760171228336314701559988265988837136877"
        "602964793593630412443037843031258069996013314495873580777960582188814309428154475376459803495160"
        "80425657567993903388456346528136104204680421818");
    const Int C("941279439087956835329455394526294471067197609823771691707811906508167811228627241437442424922888"
        "387938591707943311916478313185317269047598930596800766789751583041660891956522114808974343909003"
        "561094727087690175168101914994620010412056148716386071422903218259336629897540047282464929495794"
        "980160538151222750038366524560103626274512305390409136296247166455253586270015122070871452124659"
        "620333441693245972926907382031927220269083729707146175874875318477798583407065964246022756978197"
        "086855252367479716826489245217062482760441451801167177597714294873458202951546050541436621499579"
        "223800069501469977638905739156184233885098699550280408235998348288852201074440037754907428740960"
        "618015823154083553570518114037636926922370224420505611131984001988091401919934399724714617005897"
        "500135488079961887575026969331986331093036780373472807026369654421309310985503954347360803098275"
        "902062792587731441226116542626699442332935652348176624182436359432378462961656367971497101020731"
        "065420302603127836960904365015131245527958822640904014567290418006135244017669054246676947025367"
        "351352393330457872755842554973228549494930211750550991113510743349115395003253392789129137296067"
        "983660765279505598473972489190010296885957342691216877713093461665755046945585636116133511533181"
        "051650516961181625241231482113789592606543024225060560748712426490588585067915745081712606412782"
        "796910766778855487213117360330981244217970911445575427997669988518518045365189916977582210496678"
        "531053363118443717499601993125209091830281406520893707662591139738511972223345701997708712653763"
        "512892276857002253663249007215278980413089821584517752550989612812031933888381334969001625056518"
        "057276943961692337263071758695462348140703520258827234372767490040690550702659454541719585120505"
        "712135067685155580135143281561142634076418654135924485207118172353078780700699734780396120994143"
        "716029317301420250535484067709369340528069799246538067673610925024961090335922987435452199389704"
        "773372478103809621715477798504872961472979442844473080973557699277");
    const Int D("858950605756751573572054747882496521729682056749196573997943063022559654961952821025097008088449"
        "463667641862972936758330027030666633902826975683784007256959405141360499276794038298866266343752"
        "085968029809898891858225827442252965214880191411416025818951453049580373702316223777425890750457"
        "232529431087998537867591622586499599355911094716705263556243332530742093180932039498367116666916"
        "219186847243776180039661963223816713015484517515629519476791248342567750653881451136585749109653"
        "009705536961668967593211219304408621042771604273104664532948857067466179167863927935063877836712"
        "627726802817696529162237339270937131132775895844809655260187276878262132764660154746487475756837"
        "369457334703990266340914344890131048047199348593693206438855928447147479288090264471995892507468"
        "181010902540524595035646517879979647404385125565210333017496815282191842802953434098580673074463"
        "323401851833082139850698895518503565456443466100722373635530428194817852267493663699891379282707"
        "901463686395739902241534385990225");
    CHECK(A > (Int(1) << 4000));
    CHECK(B > (Int(1) << 4000));
    CHECK(C > (Int(1) << 6000));
    CHECK(D > (Int(1) << 3000));
    CHECK_INT_EQ(A * B, "170857754675458546299231870569042244542301006317005562463998756709488200322359705579104481969864"
                 "725328751022910412545664928239571909871424435561900868479180681146370842695654116931358558405613"
                 "561536810451930631374251571549303812313047664386152207364496347464979962301242051571089062353677"
                 "379504256852720747586227940600187862016164836842965699351563133526797407377323922443529977862597"
                 "994845987179644875857454984258473332463264223921662901554130002608723564086724158863779755867423"
                 "074673251557060920610954036819203358956442415560417076153645676371542040105732180105911327681735"
                 "787626337277135764100648958440325186772584398645870231258189955858168444433808647372475708159625"
                 "268654459088007119700456352132942624074147802183917394693709070284871798284855725952748215578978"
                 "198671440142183000450113441806691930790344328455055404434898344039146954982241220288100921959720"
                 "138230306916338527276951485701061805159198121261685081425693050755302864810079994479342130968771"
                 "978588674130408795034793579892204171492435408799862054657563330113434859539161916209078190073373"
                 "710707397433589144168629657650920554933793950299405799155309433470222403954485170815213193835616"
                 "863581289100402397481990352776952854744446794029715293889153094242628647087077566325436365701408"
                 "847867988968630688111907782264533886859065378645629399479276655499520283056994185922376646722910"
                 "186661139257298802701121291781522890902379005528315502431229577536593427318954124608712254639644"
                 "938917534192823505058754658929267247334749438627718816529550901020584137170746522855989717280087"
                 "909354013321355614134209756559807852281462813812073501194785652621209033457320340887239906649061"
                 "877056293570591177955524685154028401973495162412243922980380234566625258448345157525132234010815"
                 "113699803586247633391563695211615434513915294319173764946676858890198840120771997111928002453585"
                 "993210536469417785331609077631847002113507886463726315080160012560740471500254821260731125860583"
                 "908923013273676288922265560712356355962660260576087994420870996283363088802597032874834136037355"
                 "212228329871414488267445864331252816824885250280957167653858156611347372890480064387099890286414"
                 "458989126656651159514775907041913974164468849369184622413697138964012646275895511525953098617878"
                 "280898977702134021635161821626149120927826987570044991675200662024998097924034819082250793761179"
                 "045497842537212567156932659053708512060518311888136575543844922701300631842975694117942861356309"
                 "518166362629683519922164257762597152590508022016007974897568341706285440911101957319077690164381"
                 "661698552130023976795088099159116326332555697303571865277655022571415673640646986225388527962");
    CHECK_INT_EQ(C * D, "808512544390975868620953478154980556524533618083356700280113106081814886383484536296829013277498"
                 "557990041528524968503854344898287385041773322594275359083336240734509737382436049507866564784114"
                 "377556035804660140710023080059108921801760529534270712294845996383631989157269295858736150830433"
                 "586189157373844340948513875045393190195032697015878991537080153682074508562555613371857176254819"
                 "947151292983478325125714137700212789212958217446228507555899634039724448901444035434982084984268"
                 "625065835735633337428143420299655553443699745076768137207644045966661526272618047370978739351448"
                 "915694953924015718971848858717324153365034281278767135231172952288721744774774270393219862611095"
                 "371736872224172571105366036054765292933799934476594171062236557841698059878528316886524252722919"
                 "110400490279890860891689421266292922221947806061639065825860902218450264486843714750996631147417"
                 "046354223792850083028264221803661511455360014315333246033725560321038479111553195287291093338514"
                 "659678503838154846787505876681362710690197548458138400145325696812289682190578941502678420939144"
                 "850414859930784669044824669552151859704403475856041324496147942104743581433686846762453698477711"
                 "231303002736057102977989924464115163547434866834305250569167071288084944807351297410844942927491"
                 "355347319110379903495000151511455251977637955973206557398422192070799953586279661815279496858453"
                 "938097555843850014469659158753776069188705027612646532342266859085955536317332610023196930697693"
                 "474983363278227204342165147012229628560888256893426019042046687663917393827663179195439634020190"
                 "404163371761002443096233373823051274800534678387459796570904764543957282689846907380333645578918"
                 "496356012242881057822994208700326041885085796785065800232139872239244881668265580610974657249085"
                 "762391309233195652950663522637549543281605505160438516420350710981527085063303152595962479903903"
                 "548250834882955005226202616886593491279276558207220853472870493402977898987021648859999354801088"
                 "097156478085622525977609827665002446268889638298016072533334672746319378488940081105845025963457"
                 "999216814350618583889361300090675179985404593956483772081400660789710950377376977677496147126352"
                 "520716796575493187569497889005979304319918437754684546369498361567217258945718841941784155227968"
                 "718627906379526696698250708851092293245566884506379884994901888012986986583706322941602742193163"
                 "007237013479033839827934447378577246992793920651691922048356651618057278903561101369849552273453"
                 "933037800894522037903449244741356553293200724512133723555497400848684715315636353813137855217641"
                 "844529074371861349565541965987038375466469119761475227864868257747815020195471529618374789860278"
                 "476557951670336240384007496724555355294709842583224829730939080169891685762201444517286915437540"
                 "723538763095283099675056549693957844016629169773638838902268365908939322205211126103524368616939"
                 "984280678921347601853754956736959984984168110110769896613672862340382557884211851862506349876431"
                 "182001692785713792325337300797522641137782319544445940347951285388701268577897267617926312411567"
                 "325");
    std::printf("[ok] test_karatsuba_golden\n");
}

// ---------------------------------------------------------------------------
// 18. 跨多 limb 负数位运算黄金值（python 无限补码语义，>=7 limb 符号扩展路径）
// ---------------------------------------------------------------------------
static void test_crosslimb_bitwise() {
    CHECK_INT_EQ((Int(-1) << 200) & (Int(1) << 150), 0);
    CHECK_INT_EQ((Int(-1) << 200) | (Int(1) << 150),
                 "-1606938044258988848294269386381281544236233544287656452554752");
    CHECK_INT_EQ((Int(-1) << 200) ^ (Int(1) << 150),
                 "-1606938044258988848294269386381281544236233544287656452554752");
    CHECK_INT_EQ(~(Int(1) << 200), "-1606938044258990275541962092341162602522202993782792835301377");
    CHECK_INT_EQ((-(Int(1) << 200)) >> 100, "-1267650600228229401496703205376");
    CHECK_INT_EQ((-(Int(1) << 200) + 1) >> 100, "-1267650600228229401496703205376");
    CHECK_INT_EQ((-(Int(1) << 200) - 1) >> 100, "-1267650600228229401496703205377");
    CHECK_INT_EQ(((Int(1) << 200) + 123) >> 64, "87112285931760246646623899502532662132736");
    std::printf("[ok] test_crosslimb_bitwise\n");
}

// ---------------------------------------------------------------------------
// 19. 除法定向边界：单 limb 快速路径 + Knuth D（m=0、shift=0/1）
// ---------------------------------------------------------------------------
static void test_division_directed() {
    // 除数 = 1 / 2^32-1 / 2^31（单 limb 快速路径边界）
    CHECK_INT_EQ(Int("18446744073709551616") / Int(1), "18446744073709551616"); // 2^64 / 1
    CHECK_INT_EQ(Int("18446744073709551616") % Int(1), 0);
    CHECK_INT_EQ(Int("18446744073709551616") / Int("4294967295"), 4294967297);  // 2^64/(2^32-1)
    CHECK_INT_EQ(Int("18446744073709551616") % Int("4294967295"), 1);
    CHECK_INT_EQ(Int("18446744073709551615") / Int("4294967295"), 4294967297);  // (2^64-1)/(2^32-1)
    CHECK_INT_EQ(Int("18446744073709551615") % Int("4294967295"), 0);
    CHECK_INT_EQ(pow(Int(2), 96) / Int("4294967295"), "18446744078004518913");   // 2^96/(2^32-1)
    CHECK_INT_EQ(pow(Int(2), 96) % Int("4294967295"), 1);
    CHECK_INT_EQ(Int("18446744073709551616") / Int("2147483648"), 8589934592);   // 2^64/2^31
    CHECK_INT_EQ(Int("18446744073709551616") % Int("2147483648"), 0);
    // Knuth D：被除数与除数同 limb 数（m=0），归一化 shift=0（2^63+1）
    CHECK_INT_EQ(Int("18446744073709551615") / Int("9223372036854775809"), 1);
    CHECK_INT_EQ(Int("18446744073709551615") % Int("9223372036854775809"), "9223372036854775806");
    // shift=1（2^62+3）
    CHECK_INT_EQ(Int("18446744073709551615") / Int("4611686018427387907"), 3);
    CHECK_INT_EQ(Int("18446744073709551615") % Int("4611686018427387907"), "4611686018427387894");
    // 3 limb vs 2 limb（m=1）
    CHECK_INT_EQ((pow(Int(2), 96) - 1) / Int("9223372036854775809"), 8589934591);
    CHECK_INT_EQ((pow(Int(2), 96) - 1) % Int("9223372036854775809"), "9223372028264841216");
    std::printf("[ok] test_division_directed\n");
}

// ---------------------------------------------------------------------------
// 20. 大移位边界（dropped 全零 / 非零的 floor 边界）
// ---------------------------------------------------------------------------
static void test_shift_boundary() {
    CHECK_INT_EQ((Int(1) << 100) >> 101, 0);                     // dropped 全零
    CHECK_INT_EQ((Int(1) << 100) >> 100, 1);
    CHECK_INT_EQ((-((Int(1) << 100))) >> 100, -1);              // 精确右移
    CHECK_INT_EQ((-((Int(1) << 100)) + 1) >> 100, -1);          // floor：-2^100+1 右移 100
    CHECK_INT_EQ((-((Int(1) << 100)) - 1) >> 100, -2);          // floor：-2^100-1 右移 100
    std::printf("[ok] test_shift_boundary\n");
}

// ---------------------------------------------------------------------------
// 16. 性能冒烟：10^4 位乘法 / 除法 / 模幂（1024 位指数）
// ---------------------------------------------------------------------------
static void test_perf() {
    std::mt19937_64 rng(42ULL);

    std::string sa, sb, sa2;
    sa.reserve(10000); sb.reserve(10000); sa2.reserve(20000);
    sa.push_back(static_cast<char>('1' + rng() % 9));
    sb.push_back(static_cast<char>('1' + rng() % 9));
    for (int i = 1; i < 10000; ++i) sa.push_back(static_cast<char>('0' + rng() % 10));
    for (int i = 1; i < 10000; ++i) sb.push_back(static_cast<char>('0' + rng() % 10));
    sa2 = sa;
    for (int i = 0; i < 10000; ++i) sa2.push_back(static_cast<char>('0' + rng() % 10));
    sa2[0] = '9';
    sb[0] = '1';

    const Int A(sa), B(sb), A2(sa2);

    const auto t0 = std::chrono::steady_clock::now();
    Int P = A * B;
    const auto t1 = std::chrono::steady_clock::now();
    Int Q = A2 / B;
    const auto t2 = std::chrono::steady_clock::now();
    Int R = A2 % B;
    const auto t3 = std::chrono::steady_clock::now();

    const double mulMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double divMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    const double modMs = std::chrono::duration<double, std::milli>(t3 - t2).count();

    CHECK(P.to_string().size() >= 19000);
    CHECK(Q.to_string().size() >= 9000);
    CHECK_INT_EQ(Q * B + R, A2);

    // 模幂：1024 位 base / mod / 指数
    std::string sbase, smod, sexp;
    sbase.reserve(309); smod.reserve(309); sexp.reserve(309);
    sbase.push_back(static_cast<char>('1' + rng() % 9));
    smod.push_back(static_cast<char>('1' + rng() % 9));
    sexp.push_back(static_cast<char>('1' + rng() % 9));
    for (int i = 1; i < 309; ++i) {
        sbase.push_back(static_cast<char>('0' + rng() % 10));
        smod.push_back(static_cast<char>('0' + rng() % 10));
        sexp.push_back(static_cast<char>('0' + rng() % 10));
    }
    const Int Mbase(sbase), Mmod(smod), Mexp(sexp);
    const auto t4 = std::chrono::steady_clock::now();
    Int MP = powMod(Mbase, Mexp, Mmod);
    const auto t5 = std::chrono::steady_clock::now();
    const double powModMs = std::chrono::duration<double, std::milli>(t5 - t4).count();
    CHECK(MP >= Int(0));
    CHECK(MP < Mmod);

    std::printf("[perf] 10^4-digit mul: %.2f ms (baseline < 100 ms)\n", mulMs);
    std::printf("[perf] 2e4/1e4-digit div: %.2f ms (baseline < 200 ms)\n", divMs);
    std::printf("[perf] 2e4/1e4-digit mod: %.2f ms\n", modMs);
    std::printf("[perf] powMod 1024-bit exp: %.2f ms (baseline < 500 ms)\n", powModMs);

    CHECK(mulMs < 100.0);
    CHECK(divMs < 200.0);
    CHECK(powModMs < 500.0);
    std::printf("[ok] test_perf\n");
}

// ---------------------------------------------------------------------------
int main() {
    std::setvbuf(stdout, NULL, _IONBF, 0);
    test_construction();
    test_arith_known();
    test_divzero();
    test_trunc_floor_semantics();
    test_compare_matrix();
    test_compound();
    test_bitwise();
    test_shift();
    test_math();
    test_number_theory();
    test_bignum_golden();
    test_conversion();
    test_divide_prec();
    test_random_int128();
    test_big_identities();
    test_karatsuba_golden();
    test_crosslimb_bitwise();
    test_division_directed();
    test_shift_boundary();
    test_perf();

    std::printf("\n== %d checks, %d failures ==\n", g_checks, g_fails);
    if (g_fails == 0) std::printf("ALL TESTS PASSED\n");
    return g_fails == 0 ? 0 : 1;
}
