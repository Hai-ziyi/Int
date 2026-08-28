#ifndef INT_H
#define INT_H

// ============================================================================
// Int — 工业级高精度大整数类（header-only, C++11, 零额外依赖, MinGW/MSVC 可移植）
//
// 内部表示（对齐 GMP / Boost.Multiprecision 工业标准）：
//   std::vector<uint32_t> limbs，基 2^32，little-endian（limbs[0] 为最低 32 位
//   组）；符号由 bool neg 单独表示。零值恒为 limbs 为空且 neg=false。
//   乘法中间量一律 uint64_t（2^32 × 2^32 < 2^64，标准 C++，无 __int128）。
//
// 算法：
//   加法/减法   ：逐 limb 进位/借位，O(n)。
//   乘法       ：Karatsuba 分治（limb 数 > 64 时），否则 O(n^2) 朴素。
//   除法       ：Knuth Algorithm D（2^32 基归一化长除法：除数最高 limb 左移
//                归一化至 >= 2^31，用前两 limb 估商，≤2 次校正；乘减后借位
//                时商减一并加回除数）。单 limb 除数走 64 位一次试商快速路径。
//   十进制 I/O ：parse 用「乘 1e9 累加 9 位分组」；to_string 用「反复除以 1e9
//                取余」，O(n^2) 仅发生在 I/O 路径。
//
// 除法取整语义（显式声明）：
//   operator/   ：C++ 标准，向零截断（trunc）。a / b 与 C/C++/__int128 一致。
//   operator%   ：C++ 标准，余数符号随被除数。恒有 a = (a/b)*b + a%b 且 |a%b| < |b|。
//   floorDiv/floorMod：Python 风格（向负无穷取整、余数符号随除数）。
//
// 位运算（显式声明，无限精度二进制补码语义，与 GMP 一致）：
//   ~a == -a - 1
//   a & b / a | b / a ^ b：操作数按符号扩展为补码 limb 逐位运算，结果按最高位
//                          判定符号并转回符号-绝对值表示。
//   a << n == a * 2^n（limb 级 + 位级移位）
//   a >> n == floor(a / 2^n)（算术右移，负数向负无穷取整）
//
// 异常：
//   std::invalid_argument —— 非法字符串 / 非法参数 / 负移位 / 负位数
//   std::domain_error     —— 除零、模幂指数非法、负数开方
//   std::overflow_error   —— 取值溢出（toLongLong / fromDouble）
// ============================================================================

#include <vector>
#include <string>
#include <cstdint>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <ostream>
#include <istream>
#include <random>
#include <climits>

class Int {
public:
    // ------------------------------------------------------------------
    // 构造 / 工厂
    // ------------------------------------------------------------------

    /// 默认构造：0
    Int() : neg(false) {}

    /// 从 long long 构造；正确处理 LLONG_MIN（避免对 2^63 取负溢出）
    Int(long long n) {
        neg = (n < 0);
        if (n < 0) {
            pushU64(static_cast<uint64_t>(-(n + 1)) + 1ull); // -(n+1)+1 在无符号域完成
        } else {
            pushU64(static_cast<uint64_t>(n));
        }
    }

    /// 从字符串构造。语法：可选 '+'/'-' 符号，随后为纯数字整数部分，可选单个
    /// '.' 起始的小数部分（小数部分被截断丢弃，保留历史行为）。边界：空串、
    /// 纯符号（"+"、"-"）、纯小数点（"."、"+."）、无整数部分（".5"）、多个
    /// 小数点（"1.2.3"）及任何非法字符均抛 invalid_argument。
    explicit Int(const std::string& str) {
        parse(str);
    }

    /// 从 double 构造。向零截断取整数部分（trunc，与 C++ double->整数转换方向
    /// 一致；修复了原实现负数用 floor 导致的语义错误）。NaN / ±Inf 抛
    /// invalid_argument；|值| >= 2^63 抛 overflow_error。
    static Int fromDouble(double d) {
        if (std::isnan(d) || std::isinf(d))
            throw std::invalid_argument("Int::fromDouble: non-finite input");
        const bool minus = (d < 0);
        double x = minus ? -d : d;
        x = std::floor(x);               // 非负值上 floor 即向零截断
        if (x >= 9223372036854775808.0)  // 2^63
            throw std::overflow_error("Int::fromDouble: value out of range");
        Int r;
        uint64_t u = static_cast<uint64_t>(x);
        while (u) {
            r.limbs.push_back(static_cast<uint32_t>(u)); // 低 32 位
            u >>= 32;
        }
        r.neg = minus;
        r.trim();
        return r;
    }

    // ------------------------------------------------------------------
    // 取值 / 转换
    // ------------------------------------------------------------------

    /// 十进制字符串表示（含符号）
    std::string to_string() const {
        if (limbs.empty()) return "0";
        Int t = *this;
        t.neg = false;
        std::vector<uint32_t> groups;   // 每个 < 1e9，低组在前
        while (!t.limbs.empty()) {
            // 单 limb 除法：t / 1e9，余数即当前 9 位组
            uint64_t rem = 0;
            for (size_t i = t.limbs.size(); i-- > 0;) {
                const uint64_t cur = (rem << 32) | t.limbs[i];
                t.limbs[i] = static_cast<uint32_t>(cur / 1000000000ull);
                rem = cur % 1000000000ull;
            }
            while (!t.limbs.empty() && t.limbs.back() == 0) t.limbs.pop_back();
            groups.push_back(static_cast<uint32_t>(rem));
        }
        std::string s;
        if (neg) s += '-';
        s += std::to_string(groups.back());
        for (size_t i = groups.size() - 1; i-- > 0;) {
            const std::string g = std::to_string(groups[i]);
            s.append(9 - g.size(), '0');
            s += g;
        }
        return s;
    }

    /// 转 long long，带范围检查；超出 long long 范围抛 overflow_error。
    /// 负值允许到 |LLONG_MIN| = 2^63。
    long long toLongLong() const {
        if (limbs.size() > 2)
            throw std::overflow_error("Int::toLongLong: value out of range");
        const uint64_t hi = limbs.size() > 1 ? limbs[1] : 0;
        const uint64_t lo = limbs.empty() ? 0 : limbs[0];
        if (neg) {
            if (hi > 0x80000000ull || (hi == 0x80000000ull && lo != 0))
                throw std::overflow_error("Int::toLongLong: value out of range");
            const uint64_t v = (hi << 32) | lo;
            if (v == 0x8000000000000000ull) return LLONG_MIN;      // 2^63 特判
            return -static_cast<long long>(v);
        }
        if (hi > 0x7FFFFFFFull)
            throw std::overflow_error("Int::toLongLong: value out of range");
        return static_cast<long long>((hi << 32) | lo);
    }

    /// 转 double（可能有精度损失）
    double toDouble() const {
        double d = 0;
        for (size_t i = limbs.size(); i-- > 0;)
            d = d * 4294967296.0 + limbs[i];
        return neg ? -d : d;
    }

    // ------------------------------------------------------------------
    // 四则运算（除法均为 C++ 标准向零截断语义，见文件头）
    // ------------------------------------------------------------------

    Int operator+(const Int& o) const {
        Int res;
        if (neg == o.neg) {
            addVec(res.limbs, limbs, o.limbs);
            res.neg = neg;
        } else {
            if (cmpAbs(*this, o) >= 0) {
                subVec(res.limbs, limbs, o.limbs);
                res.neg = neg;
            } else {
                subVec(res.limbs, o.limbs, limbs);
                res.neg = o.neg;
            }
        }
        res.trim();
        return res;
    }

    Int operator-(const Int& o) const {
        Int t = o;
        t.neg = !t.neg;
        t.trim();
        return *this + t;
    }

    Int operator*(const Int& o) const {
        Int res;
        mulAbs(res.limbs, limbs, o.limbs);
        res.neg = (neg != o.neg);
        res.trim();
        return res;
    }

    /// 向零截断除法（C++ 标准）
    Int operator/(const Int& o) const {
        Int q, r;
        divmod(*this, o, q, r, false);
        return q;
    }

    /// 取模（余数符号随被除数，C++ 标准）
    Int operator%(const Int& o) const {
        Int q, r;
        divmod(*this, o, q, r, false);
        return r;
    }

    void operator+=(const Int& o) { *this = *this + o; }
    void operator-=(const Int& o) { *this = *this - o; }
    void operator*=(const Int& o) { *this = *this * o; }
    void operator/=(const Int& o) { *this = *this / o; }
    void operator%=(const Int& o) { *this = *this % o; }

    // ------------------------------------------------------------------
    // 位运算 / 移位（无限精度二进制补码语义）
    // ------------------------------------------------------------------

    /// 按位与
    Int operator&(const Int& o) const { return bitwiseOp(*this, o, 0); }

    /// 按位或
    Int operator|(const Int& o) const { return bitwiseOp(*this, o, 1); }

    /// 按位异或
    Int operator^(const Int& o) const { return bitwiseOp(*this, o, 2); }

    /// 按位取反：~a == -a - 1（补码恒等式）
    Int operator~() const {
        Int t = *this + 1;
        t.neg = !t.neg;
        t.trim();
        return t;
    }

    /// 左移 n 位：a << n == a * 2^n；n 为负抛 invalid_argument
    Int operator<<(int n) const {
        if (n < 0) throw std::invalid_argument("Int: negative shift count");
        if (limbs.empty() || n == 0) return *this;
        const size_t limbShift = static_cast<size_t>(n) / 32;
        const int bitShift = n % 32;
        Int r;
        r.neg = neg;
        r.limbs.assign(limbShift + limbs.size() + 1, 0);
        uint64_t carry = 0;
        for (size_t i = 0; i < limbs.size(); ++i) {
            const uint64_t v = (static_cast<uint64_t>(limbs[i]) << bitShift) | carry;
            r.limbs[i + limbShift] = static_cast<uint32_t>(v);
            carry = v >> 32;
        }
        r.limbs[limbShift + limbs.size()] = static_cast<uint32_t>(carry);
        r.trim();
        return r;
    }

    /// 算术右移 n 位：a >> n == floor(a / 2^n)；n 为负抛 invalid_argument
    Int operator>>(int n) const {
        if (n < 0) throw std::invalid_argument("Int: negative shift count");
        if (limbs.empty() || n == 0) return *this;
        const size_t limbShift = static_cast<size_t>(n) / 32;
        const int bitShift = n % 32;
        if (limbShift >= limbs.size())
            return neg ? Int(-1) : Int();          // |a| < 2^n：floor(-x/2^n) = -1
        Int r;
        r.neg = neg;
        const size_t outLen = limbs.size() - limbShift;
        r.limbs.assign(outLen, 0);
        for (size_t i = 0; i < outLen; ++i) {
            uint64_t v = limbs[i + limbShift];
            if (bitShift && i + limbShift + 1 < limbs.size())
                v |= static_cast<uint64_t>(limbs[i + limbShift + 1]) << 32;
            r.limbs[i] = static_cast<uint32_t>(v >> bitShift);
        }
        // 检查被移出的位：决定负数是否向下取整（floor）
        bool dropped = false;
        if (bitShift)
            dropped = (limbs[limbShift] & ((1u << bitShift) - 1u)) != 0;
        for (size_t i = 0; i < limbShift && !dropped; ++i)
            if (limbs[i]) dropped = true;
        if (neg && dropped) {
            r = r - 1;                             // r 为 -q；r-1 = -(q+1) = floor(-x/2^n)
            r.trim();
        }
        r.trim();
        return r;
    }

    void operator&=(const Int& o) { *this = *this & o; }
    void operator|=(const Int& o) { *this = *this | o; }
    void operator^=(const Int& o) { *this = *this ^ o; }
    void operator<<=(int n)       { *this = *this << n; }
    void operator>>=(int n)       { *this = *this >> n; }

    // ------------------------------------------------------------------
    // 一元 / 自增自减 / 布尔
    // ------------------------------------------------------------------

    Int operator+() const { return *this; }

    Int operator-() const {
        Int t = *this;
        t.neg = !t.neg;
        t.trim();
        return t;
    }

    Int& operator++()    { *this += Int(1LL); return *this; }
    Int  operator++(int) { Int t = *this; ++*this; return t; }
    Int& operator--()    { *this -= Int(1LL); return *this; }
    Int  operator--(int) { Int t = *this; --*this; return t; }

    /// 非零为真
    explicit operator bool() const { return !limbs.empty(); }

    // ------------------------------------------------------------------
    // 比较（全序）
    // ------------------------------------------------------------------

    bool operator==(const Int& o) const { return neg == o.neg && limbs == o.limbs; }
    bool operator!=(const Int& o) const { return !(*this == o); }
    bool operator<(const Int& o) const  { return cmp(o) < 0; }
    bool operator>(const Int& o) const  { return cmp(o) > 0; }
    bool operator<=(const Int& o) const { return cmp(o) <= 0; }
    bool operator>=(const Int& o) const { return cmp(o) >= 0; }

    /// 与另一 Int 交换内容
    void swap(Int& o) noexcept {
        limbs.swap(o.limbs);
        std::swap(neg, o.neg);
    }

    // ------------------------------------------------------------------
    // 除法取整：C++ trunc 与 Python floor 两个风格显式接口
    // ------------------------------------------------------------------

    /// floor 除法（向负无穷），Python 风格
    friend Int floorDiv(const Int& a, const Int& b) {
        Int q, r;
        divmod(a, b, q, r, true);
        return q;
    }

    /// floor 取模（余数符号随除数），Python 风格
    friend Int floorMod(const Int& a, const Int& b) {
        Int q, r;
        divmod(a, b, q, r, true);
        return r;
    }

    /// 向零截断除法，与 operator/ 等价
    friend Int truncDiv(const Int& a, const Int& b) {
        Int q, r;
        divmod(a, b, q, r, false);
        return q;
    }

    /// 向零截断取模（余数符号随被除数），与 operator% 等价
    friend Int truncMod(const Int& a, const Int& b) {
        Int q, r;
        divmod(a, b, q, r, false);
        return r;
    }

    // ------------------------------------------------------------------
    // 流 I/O
    // ------------------------------------------------------------------

    friend std::ostream& operator<<(std::ostream& os, const Int& x) {
        return os << x.to_string();
    }

    /// 读入一个空白分隔 token 并解析；解析失败置 failbit（x 保持原值）
    friend std::istream& operator>>(std::istream& is, Int& x) {
        std::string s;
        is >> s;
        if (!is) return is;
        try {
            x = Int(s);
        } catch (...) {
            is.setstate(std::ios::failbit);
        }
        return is;
    }

    // ------------------------------------------------------------------
    // 数学工具
    // ------------------------------------------------------------------

    /// 绝对值
    friend Int abs(Int v) {
        v.neg = false;
        v.trim();
        return v;
    }

    /// 恒等函数（历史兼容占位）
    friend Int floor_value(Int v) {
        return v;
    }

    /// 最大公约数（非负）
    friend Int gcd(Int a, Int b) {
        a = abs(a);
        b = abs(b);
        while (!b.limbs.empty()) {
            const Int t = a % b;   // a、b 非负，trunc 与 floor 一致
            a = b;
            b = t;
        }
        return a;
    }

    /// 最小公倍数（非负；任一为 0 则结果为 0）
    friend Int lcm(Int a, Int b) {
        if (a.limbs.empty() || b.limbs.empty()) return Int();
        a = abs(a);
        b = abs(b);
        return (a / gcd(a, b)) * b;
    }

    /// 快速幂，指数为无符号
    friend Int pow(Int base, unsigned long long exp) {
        Int res(1LL);
        while (exp) {
            if (exp & 1) res = res * base;
            base = base * base;
            exp >>= 1;
        }
        return res;
    }

    /// 模幂：base^exp mod mod（快速幂 + 逐步取模）。
    /// exp 为负抛 domain_error；mod == 0 抛 domain_error；结果 ∈ [0, |mod|)。
    friend Int powMod(Int base, Int exp, Int mod) {
        if (mod.limbs.empty())
            throw std::domain_error("Int::powMod: zero modulus");
        if (exp.neg)
            throw std::domain_error("Int::powMod: negative exponent");
        mod = abs(mod);
        if (mod == 1) return Int();
        base = base % mod;
        if (base.neg) base += mod;      // 保持 base ∈ [0, mod)
        Int res(1LL);
        while (!exp.isZero()) {
            if (exp.limbs[0] & 1) res = (res * base) % mod;
            base = (base * base) % mod;
            exp >>= 1;
        }
        return res;
    }

    /// 整数平方根 floor(sqrt(v))；负参数抛 domain_error（牛顿迭代 + 校正）
    friend Int sqrt(const Int& v) {
        if (v.neg)
            throw std::domain_error("Int::sqrt: negative argument");
        if (v.limbs.empty()) return Int();
        const int bits = bitLength(v.limbs);
        Int x = Int(1) << ((bits + 1) / 2);   // 严格大于 sqrt 的初值
        for (;;) {
            const Int y = (x + v / x) >> 1;
            if (y >= x) break;
            x = y;
        }
        while ((x + 1) * (x + 1) <= v) x = x + 1;
        while (x * x > v)              x = x - 1;
        return x;
    }

    /// Miller-Rabin 素性检测：先小素数试除，再 rounds 轮随机基（2 轮以上）。
    /// 返回 true 表示「可能是素数」（错误概率 <= 4^(-rounds)）。
    bool isProbablePrime(int rounds) const {        if (neg || *this < 2) return false;
        if (*this == 2) return true;
        if ((limbs[0] & 1u) == 0) return false;   // 非 2 的偶数
        // 小素数试除
        const std::vector<uint32_t>& sp = smallPrimes();
        for (size_t i = 0; i < sp.size(); ++i) {
            const Int r = *this % Int((long long)sp[i]);
            if (r == 0) return *this == Int((long long)sp[i]);
        }
        if (rounds < 1) rounds = 1;
        if (*this < 4) return true;   // 显式保护：不依赖 smallPrimes 表对 3 的覆盖
        // n - 1 = d * 2^s
        Int d = *this - 1;
        int s = 0;
        while ((d.limbs[0] & 1u) == 0) { d >>= 1; ++s; }
        for (int i = 0; i < rounds; ++i) {
            const Int a = randomBelow(*this - 3) + 2;   // a ∈ [2, n-2]
            Int x = powMod(a, d, *this);
            if (x == 1 || x == *this - 1) continue;
            bool composite = true;
            for (int r = 1; r < s; ++r) {
                x = (x * x) % *this;
                if (x == *this - 1) { composite = false; break; }
                if (x == 1) break;                     // 中途出现 1 → 合数
            }
            if (composite) return false;
        }
        return true;
    }

    /// 生成 [0, 2^nbits) 均匀随机数。熵源 std::random_device 混合
    /// std::mt19937_64，非加密安全。nbits 为负抛 invalid_argument。
    friend Int randomBits(int nbits);

    /// 生成 [0, limit) 均匀随机数（拒绝采样）。limit <= 0 抛 invalid_argument。
    friend Int randomBelow(const Int& limit);

    // ------------------------------------------------------------------
    // 定点除法：返回带符号十进制串，N 位小数（截断不舍入）
    // ------------------------------------------------------------------

    /// 商部分向零截断，小数部分按 |余数|/|除数| 长除展开；负数正确带符号。
    /// 例如 divide_prec(-5, 2, 2) == "-2.50"。
    static std::string divide_prec(Int a, Int b, int N) {
        if (b.limbs.empty())
            throw std::domain_error("Int::divide_prec: division by zero");
        if (N < 0)
            throw std::invalid_argument("Int::divide_prec: negative precision");
        const bool resultNeg = (a.neg != b.neg);
        const Int q = truncDiv(a, b);
        const Int r = truncMod(a, b);
        std::string s = q.to_string();
        if (N > 0) {
            // 商为 0 但整体为负（如 1/-3）时，需输出 "-0.xxx"
            if (q.limbs.empty() && resultNeg && !r.limbs.empty()) s = "-0";
            s += '.';
            Int rr = abs(r);
            const Int bb = abs(b);
            for (int i = 0; i < N; ++i) {
                rr = rr * 10;
                const Int d = rr / bb;        // rr、bb 非负，digit ∈ [0, 9]
                s += d.to_string();
                rr = rr % bb;
            }
        }
        return s;
    }

private:
    // ------------------------------------------------------------------
    // 内部表示与基本不变量
    // ------------------------------------------------------------------

    std::vector<uint32_t> limbs;   // little-endian，基 2^32；空向量 == 0
    bool neg;                      // 符号；零值恒为 neg == false

    static constexpr size_t KARATSUBA_THRESHOLD = 64;   // 乘法阈值（limb）

    /// Miller-Rabin 预试除的小素数表（函数内 static，避免 header-only 下
    /// static constexpr 数组成员 ODR 链接问题）
    static const std::vector<uint32_t>& smallPrimes() {
        static const std::vector<uint32_t> p = {
            3u,5u,7u,11u,13u,17u,19u,23u,29u,31u,37u,41u,43u,47u,53u,59u,61u,
            67u,71u,73u,79u,83u,89u,97u,101u,103u,107u,109u,113u,127u,131u,
            137u,139u,149u,151u,157u,163u,167u,173u,179u,181u,191u,193u,197u,
            199u,211u,223u,227u,229u,233u,239u,241u,251u,257u,263u,269u,271u,
            277u,281u,283u,293u
        };
        return p;
    }

    /// 去高位零；空向量则符号归正
    void trim() {
        while (!limbs.empty() && limbs.back() == 0) limbs.pop_back();
        if (limbs.empty()) neg = false;
    }

    bool isZero() const { return limbs.empty(); }

    void clear() { limbs.clear(); neg = false; }

    /// 把 uint64 按基 2^32 分解写入 limbs（低组在前）
    void pushU64(uint64_t u) {
        limbs.clear();
        while (u) {
            limbs.push_back(static_cast<uint32_t>(u));
            u >>= 32;
        }
    }

    // ------------------------------------------------------------------
    // 字符串解析（构造用）
    // ------------------------------------------------------------------

    void parse(const std::string& str) {
        limbs.clear();
        neg = false;
        if (str.empty())
            throw std::invalid_argument("Int: empty string");
        size_t i = 0;
        const size_t len = str.size();
        if (str[0] == '+' || str[0] == '-') {
            neg = (str[0] == '-');
            i = 1;
        }
        const size_t intBegin = i;
        while (i < len && std::isdigit(static_cast<unsigned char>(str[i]))) ++i;
        const size_t intEnd = i;
        if (i < len && str[i] == '.') ++i;          // 小数部分截断（历史行为）
        while (i < len && std::isdigit(static_cast<unsigned char>(str[i]))) ++i;
        if (i < len)
            throw std::invalid_argument("Int: invalid character in \"" + str + "\"");
        if (intEnd == intBegin)
            throw std::invalid_argument("Int: no integer digits in \"" + str + "\"");
        size_t p = intBegin;                        // 跳过前导零
        while (p < intEnd && str[p] == '0') ++p;
        if (p == intEnd) { neg = false; return; }   // 全零
        // 从右向左每 9 位一组（低组在前），再自最高组向最低组累加：x = x*1e9 + group
        std::vector<uint32_t> groups;
        for (size_t end = intEnd; end > p; ) {
            const size_t start = (end >= 9 + p) ? end - 9 : p;
            uint32_t g = 0;
            for (size_t k = start; k < end; ++k)
                g = g * 10 + static_cast<uint32_t>(str[k] - '0');
            groups.push_back(g);
            end = start;
        }
        for (size_t i = groups.size(); i-- > 0;) {
            mulSmallLimb(1000000000u);
            addSmallLimb(groups[i]);
        }
    }

    /// limbs *= m（m 为单 limb，m 非零）
    void mulSmallLimb(uint32_t m) {
        uint64_t carry = 0;
        for (size_t i = 0; i < limbs.size(); ++i) {
            const uint64_t v = static_cast<uint64_t>(limbs[i]) * m + carry;
            limbs[i] = static_cast<uint32_t>(v);
            carry = v >> 32;
        }
        if (carry) limbs.push_back(static_cast<uint32_t>(carry));
    }

    /// limbs += g（g 为单 limb）
    void addSmallLimb(uint32_t g) {
        uint64_t carry = g;
        for (size_t i = 0; i < limbs.size() && carry; ++i) {
            const uint64_t v = static_cast<uint64_t>(limbs[i]) + carry;
            limbs[i] = static_cast<uint32_t>(v);
            carry = v >> 32;
        }
        if (carry) limbs.push_back(static_cast<uint32_t>(carry));
    }

    // ------------------------------------------------------------------
    // 比较
    // ------------------------------------------------------------------

    static int cmpAbs(const Int& a, const Int& b) {
        if (a.limbs.size() != b.limbs.size())
            return a.limbs.size() < b.limbs.size() ? -1 : 1;
        for (size_t i = a.limbs.size(); i-- > 0;) {
            if (a.limbs[i] != b.limbs[i])
                return a.limbs[i] < b.limbs[i] ? -1 : 1;
        }
        return 0;
    }

    int cmp(const Int& o) const {
        if (neg != o.neg) return neg ? -1 : 1;
        const int r = cmpAbs(*this, o);
        return neg ? -r : r;
    }

    static int cmpVec(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        for (size_t i = a.size(); i-- > 0;) {
            if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
        }
        return 0;
    }

    /// 精确位长（最高 limb 的二进制位长）
    static int bitLength(const std::vector<uint32_t>& v) {
        if (v.empty()) return 0;
        uint32_t top = v.back();
        int bits = 0;
        while (top) { ++bits; top >>= 1; }
        return bits + static_cast<int>(v.size() - 1) * 32;
    }

    /// 前导零计数（x 非零）
    static int clz32(uint32_t x) {
        int n = 0;
        if ((x & 0xFFFF0000u) == 0) { n += 16; x <<= 16; }
        if ((x & 0xFF000000u) == 0) { n += 8;  x <<= 8;  }
        if ((x & 0xF0000000u) == 0) { n += 4;  x <<= 4;  }
        if ((x & 0xC0000000u) == 0) { n += 2;  x <<= 2;  }
        if ((x & 0x80000000u) == 0) { n += 1;             }
        return n;
    }

    // ------------------------------------------------------------------
    // 加减（绝对值语义）
    // ------------------------------------------------------------------

    /// res = a + b
    static void addVec(std::vector<uint32_t>& res, const std::vector<uint32_t>& a,
                       const std::vector<uint32_t>& b) {
        const size_t n = a.size() > b.size() ? a.size() : b.size();
        res.clear();
        res.reserve(n + 1);
        uint64_t carry = 0;
        for (size_t i = 0; i < n; ++i) {
            const uint64_t v = carry + (i < a.size() ? a[i] : 0) + (i < b.size() ? b[i] : 0);
            res.push_back(static_cast<uint32_t>(v));
            carry = v >> 32;
        }
        if (carry) res.push_back(static_cast<uint32_t>(carry));
    }

    /// res = a - b（绝对值减法，前置条件 a >= b（按 limb 数值），结果非负）
    static void subVec(std::vector<uint32_t>& res, const std::vector<uint32_t>& a,
                       const std::vector<uint32_t>& b) {
        res.clear();
        res.reserve(a.size());
        int64_t borrow = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            int64_t d = static_cast<int64_t>(a[i]) - borrow
                      - (i < b.size() ? static_cast<int64_t>(b[i]) : 0);
            if (d < 0) { d += 0x100000000ll; borrow = 1; } else borrow = 0;
            res.push_back(static_cast<uint32_t>(d));
        }
        while (!res.empty() && res.back() == 0) res.pop_back();
    }

    /// a -= b（就地，绝对值减法，前置条件 a >= b（按 limb 数值）；Karatsuba 中间步骤用）
    static void subSmall(std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        int64_t borrow = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            int64_t d = static_cast<int64_t>(a[i]) - borrow
                      - (i < b.size() ? static_cast<int64_t>(b[i]) : 0);
            if (d < 0) { d += 0x100000000ll; borrow = 1; } else borrow = 0;
            a[i] = static_cast<uint32_t>(d);
        }
        while (!a.empty() && a.back() == 0) a.pop_back();
    }

    // ------------------------------------------------------------------
    // 乘法：朴素 + Karatsuba（中间量全部 uint64_t，无 __int128）
    // ------------------------------------------------------------------

    /// 朴素学校乘法，res = a * b
    static void naiveMulInto(std::vector<uint32_t>& res, const std::vector<uint32_t>& a,
                             const std::vector<uint32_t>& b) {
        if (a.empty() || b.empty()) { res.clear(); return; }
        res.assign(a.size() + b.size(), 0);
        for (size_t i = 0; i < a.size(); ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < b.size(); ++j) {
                const uint64_t cur = static_cast<uint64_t>(a[i]) * b[j] + res[i + j] + carry;
                res[i + j] = static_cast<uint32_t>(cur);
                carry = cur >> 32;
            }
            size_t k = i + b.size();
            while (carry) {
                const uint64_t cur = static_cast<uint64_t>(res[k]) + carry;
                res[k] = static_cast<uint32_t>(cur);
                carry = cur >> 32;
                ++k;
            }
        }
        while (!res.empty() && res.back() == 0) res.pop_back();
    }

    /// res = a + b（Karatsuba 子步骤用）
    static void addSmall(std::vector<uint32_t>& res, const std::vector<uint32_t>& a,
                         const std::vector<uint32_t>& b) {
        const size_t n = a.size() > b.size() ? a.size() : b.size();
        res.clear();
        res.reserve(n + 1);
        uint64_t carry = 0;
        for (size_t i = 0; i < n; ++i) {
            const uint64_t v = carry + (i < a.size() ? a[i] : 0) + (i < b.size() ? b[i] : 0);
            res.push_back(static_cast<uint32_t>(v));
            carry = v >> 32;
        }
        if (carry) res.push_back(static_cast<uint32_t>(carry));
    }

    /// out[shift..] += z（按 limb 移位累加，每步归约，uint64 中间量安全）
    static void addShifted(std::vector<uint64_t>& out, const std::vector<uint32_t>& z,
                           size_t shift) {
        uint64_t carry = 0;
        size_t i = 0;
        for (; i < z.size(); ++i) {
            const uint64_t v = out[i + shift] + z[i] + carry;
            out[i + shift] = static_cast<uint32_t>(v);
            carry = v >> 32;
        }
        while (carry) {
            const uint64_t v = out[i + shift] + carry;
            out[i + shift] = static_cast<uint32_t>(v);
            carry = v >> 32;
            ++i;
        }
    }

    /// Karatsuba 分治乘法：out = a * b。
    /// 拆分 a = a0 + a1*B^m（m = max(len)/2），z0=a0b0, z2=a1b1,
    /// z1=(a0+a1)(b0+b1)-z0-z2，结果 = z0 + z1*B^m + z2*B^2m。
    static void karMulRec(std::vector<uint32_t>& out, const std::vector<uint32_t>& a,
                          const std::vector<uint32_t>& b) {
        const size_t n = a.size() > b.size() ? a.size() : b.size();
        if (n <= KARATSUBA_THRESHOLD || a.size() < 2 || b.size() < 2) {
            naiveMulInto(out, a, b);
            return;
        }
        const size_t m = n / 2;
        const size_t aSplit = m < a.size() ? m : a.size();
        const size_t bSplit = m < b.size() ? m : b.size();
        const std::vector<uint32_t> a0(a.begin(), a.begin() + aSplit);
        const std::vector<uint32_t> a1(a.begin() + aSplit, a.end());
        const std::vector<uint32_t> b0(b.begin(), b.begin() + bSplit);
        const std::vector<uint32_t> b1(b.begin() + bSplit, b.end());
        std::vector<uint32_t> z0, z2;
        karMulRec(z0, a0, b0);
        karMulRec(z2, a1, b1);
        std::vector<uint32_t> s, t;
        addSmall(s, a0, a1);
        addSmall(t, b0, b1);
        std::vector<uint32_t> z1;
        karMulRec(z1, s, t);
        subSmall(z1, z0);   // z1 = (a0+a1)(b0+b1) - a0b0 - a1b1 >= 0
        subSmall(z1, z2);
        std::vector<uint64_t> tmp(a.size() + b.size(), 0);
        // tmp 大小 = a.size()+b.size()：乘积上界 < B^(a.size()+b.size())，而
        // z0、z1*B^m、z2*B^2m 均为最终乘积的真值子项（Karatsuba 恒等式），任一项
        // 的最高 limb 索引 < a.size()+b.size()，故三次 addShifted 的进位传播不会越界。
        addShifted(tmp, z0, 0);
        addShifted(tmp, z1, m);
        addShifted(tmp, z2, 2 * m);
        out.assign(tmp.begin(), tmp.end());
        while (!out.empty() && out.back() == 0) out.pop_back();
    }

    /// 乘法分发：超过阈值用 Karatsuba，否则朴素
    static void mulAbs(std::vector<uint32_t>& res, const std::vector<uint32_t>& a,
                       const std::vector<uint32_t>& b) {
        if (a.empty() || b.empty()) { res.clear(); return; }
        if (std::max(a.size(), b.size()) <= KARATSUBA_THRESHOLD)
            naiveMulInto(res, a, b);
        else
            karMulRec(res, a, b);
    }

    // ------------------------------------------------------------------
    // 位运算辅助：补码转换
    // ------------------------------------------------------------------

    /// 转为补码表示：返回 limbs.size()+1 个 limb，末尾为符号扩展位
    ///（非负为 0，负数为 0xFFFFFFFF），无限扩展语义。
    std::vector<uint32_t> twoComp() const {
        std::vector<uint32_t> out;
        if (limbs.empty()) { out.push_back(0); return out; }
        if (!neg) {
            out = limbs;
            out.push_back(0);
            return out;
        }
        // 负：~|a| + 1
        uint64_t carry = 1;
        for (size_t i = 0; i < limbs.size(); ++i) {
            const uint64_t v = (0xFFFFFFFFull - limbs[i]) + carry;
            out.push_back(static_cast<uint32_t>(v));
            carry = v >> 32;
        }
        if (carry) out.push_back(static_cast<uint32_t>(carry));
        // 注：此处 carry 恒为 0（trim 保证 limbs.back() != 0，故 ~最高 limb + carry
        //     <= 0xFFFFFFFF），保留该分支仅为防御。
        out.push_back(0xFFFFFFFFu);            // 符号扩展位（负数全 1）
        return out;
    }

    /// 从补码 limb 序列恢复符号-绝对值表示；最高 limb MSB 为符号位
    static Int fromTwoComp(const std::vector<uint32_t>& res) {
        Int r;
        if ((res.back() & 0x80000000u) == 0) {
            r.neg = false;
            r.limbs = res;
            r.trim();
            return r;
        }
        r.neg = true;
        uint64_t carry = 1;                    // ~x + 1
        for (size_t i = 0; i < res.size(); ++i) {
            const uint64_t v = (0xFFFFFFFFull - res[i]) + carry;
            r.limbs.push_back(static_cast<uint32_t>(v));
            carry = v >> 32;
        }
        if (carry) r.limbs.push_back(static_cast<uint32_t>(carry)); // 回绕进位
        r.trim();
        return r;
    }

    /// & | ^ 公共实现（op: 0=and, 1=or, 2=xor）
    static Int bitwiseOp(const Int& a, const Int& b, int op) {
        std::vector<uint32_t> ta = a.twoComp();
        std::vector<uint32_t> tb = b.twoComp();
        const size_t L = std::max(ta.size(), tb.size());
        ta.resize(L, (ta.back() & 0x80000000u) ? 0xFFFFFFFFu : 0u); // 符号扩展
        tb.resize(L, (tb.back() & 0x80000000u) ? 0xFFFFFFFFu : 0u);
        std::vector<uint32_t> res(L);
        for (size_t i = 0; i < L; ++i) {
            if (op == 0)       res[i] = ta[i] & tb[i];
            else if (op == 1)  res[i] = ta[i] | tb[i];
            else               res[i] = ta[i] ^ tb[i];
        }
        return fromTwoComp(res);
    }

    // ------------------------------------------------------------------
    // 除法：Knuth Algorithm D（2^32 基归一化长除法）
    // ------------------------------------------------------------------

    /// 向量左移 0..31 位（Knuth 归一化用），out 长度 = in.size()+1
    static void shlSmall(const std::vector<uint32_t>& in, int shift,
                         std::vector<uint32_t>& out) {
        out.assign(in.size() + 1, 0);
        uint64_t carry = 0;
        for (size_t i = 0; i < in.size(); ++i) {
            const uint64_t v = (static_cast<uint64_t>(in[i]) << shift) | carry;
            out[i] = static_cast<uint32_t>(v);
            carry = v >> 32;
        }
        out[in.size()] = static_cast<uint32_t>(carry);
    }

    /// 向量右移 0..31 位，只取前 n 个 limb
    static void shrSmall(const std::vector<uint32_t>& in, int shift,
                         std::vector<uint32_t>& out, size_t n) {
        out.assign(n, 0);
        for (size_t i = 0; i < n; ++i) {
            uint64_t v = static_cast<uint64_t>(in[i]) >> shift;
            if (shift && i + 1 < in.size())
                v |= static_cast<uint64_t>(in[i + 1]) << (32 - shift);
            out[i] = static_cast<uint32_t>(v);
        }
    }

    /// 绝对值除法 q = a/b, r = a%b（前置条件 a >= 0, b > 0，结果均非负）。
    /// 单 limb 除数走 64 位快速路径；多 limb 用 Knuth D：
    ///   归一化（shift = clz(v[n-1])，v[n-1] >= 2^31 保证估商误差 <= 2）
    ///   用前两 limb 估商 + ≤2 次校正；乘减后借位则商减一并加回除数。
    static void divmodAbs(const Int& a, const Int& b, Int& q, Int& r) {
        if (cmpAbs(a, b) < 0) { q.clear(); r = a; return; }
        const std::vector<uint32_t>& u0 = a.limbs;
        const std::vector<uint32_t>& v0 = b.limbs;
        const size_t n = v0.size();
        // ---- 单 limb 除数：64 位一次试商 ----
        if (n == 1) {
            const uint32_t dv = v0[0];
            q.limbs.assign(u0.size(), 0);
            uint64_t rem = 0;
            for (size_t i = u0.size(); i-- > 0;) {
                const uint64_t cur = (rem << 32) | u0[i];
                q.limbs[i] = static_cast<uint32_t>(cur / dv);
                rem = cur % dv;
            }
            q.trim();
            r.clear();
            if (rem) r.limbs.push_back(static_cast<uint32_t>(rem));
            return;
        }
        // ---- Knuth Algorithm D ----
        const size_t m = u0.size() - n;            // 商有 m+1 个 limb
        const int shift = clz32(v0[n - 1]);        // 归一化位移
        std::vector<uint32_t> u, v;
        shlSmall(u0, shift, u);                    // u 长度 m+n+1
        shlSmall(v0, shift, v);                    // v 长度 n+1，v[n] 恒 0（shift=clz）
        v.resize(n);
        q.limbs.assign(m + 1, 0);
        const uint64_t B = 0x100000000ull;
        for (size_t jj = m + 1; jj-- > 0;) {
            // D3: 估商（用前两 limb）
            const uint64_t num = (static_cast<uint64_t>(u[jj + n]) << 32) | u[jj + n - 1];
            uint64_t qhat = num / v[n - 1];
            uint64_t rhat = num % v[n - 1];
            const uint64_t vn2 = v[n - 2];
            // 校正循环：qhat 至多减到真商（归一化保证 ≤2 次）
            while (qhat >= B || qhat * vn2 > (rhat << 32) + u[jj + n - 2]) {
                --qhat;
                rhat += v[n - 1];
                if (rhat >= B) break;
            }
            // D4: 乘减 u[j..j+n] -= qhat * v
            uint64_t carry = 0;
            int64_t borrow = 0;
            for (size_t i = 0; i < n; ++i) {
                const uint64_t p = qhat * v[i] + carry;
                carry = p >> 32;
                int64_t d = static_cast<int64_t>(u[jj + i])
                          - static_cast<int64_t>(static_cast<uint32_t>(p)) - borrow;
                if (d < 0) { d += static_cast<int64_t>(B); borrow = 1; }
                else borrow = 0;
                u[jj + i] = static_cast<uint32_t>(d);
            }
            // D5: 顶位借位 → 商减一、加回除数
            int64_t d = static_cast<int64_t>(u[jj + n]) - static_cast<int64_t>(carry) - borrow;
            if (d < 0) {
                d += static_cast<int64_t>(B);
                --qhat;
                uint64_t c = 0;
                for (size_t i = 0; i < n; ++i) {
                    const uint64_t s = static_cast<uint64_t>(u[jj + i]) + v[i] + c;
                    u[jj + i] = static_cast<uint32_t>(s);
                    c = s >> 32;
                }
                d += static_cast<int64_t>(c);
                if (d >= static_cast<int64_t>(B)) d -= static_cast<int64_t>(B); // 回绕进位
            }
            u[jj + n] = static_cast<uint32_t>(d);
            q.limbs[jj] = static_cast<uint32_t>(qhat);   // D6
        }
        // 余数 = u 前 n 个 limb 右移 shift 位
        shrSmall(u, shift, r.limbs, n);
        r.trim();
        q.trim();
    }

    /// 带符号除法：floorMode=false 向零截断（C++ 标准），true 为 floor（Python）
    static void divmod(const Int& a, const Int& b, Int& q, Int& r, bool floorMode) {
        if (b.limbs.empty())
            throw std::domain_error("Int: division by zero");
        if (a.limbs.empty()) { q.clear(); r.clear(); return; }
        Int aa = a; aa.neg = false;
        Int bb = b; bb.neg = false;
        Int qa, ra;
        divmodAbs(aa, bb, qa, ra);
        q = qa;
        q.neg = (a.neg != b.neg);
        q.trim();
        r = ra;
        r.neg = a.neg;
        r.trim();
        // floor 语义：异号且余数非零时，商减一、余数加除数
        if (floorMode && !ra.limbs.empty() && (a.neg != b.neg)) {
            q = q - 1;
            r = r + b;
            r.trim();
        }
    }

    // ------------------------------------------------------------------
    // 随机数熵源（std::random_device 混合 std::mt19937_64，非加密安全）
    // ------------------------------------------------------------------

    static std::mt19937_64& rngGen() {
        static std::mt19937_64 g = []() {
            std::random_device rd;
            std::seed_seq seq{ rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd() };
            return std::mt19937_64(seq);
        }();
        return g;
    }

    static uint32_t rand32() {
        return static_cast<uint32_t>(rngGen()());
    }
};

// ---------------------------------------------------------------------------
// 随机数原语（类外定义：friend 授权访问私有成员；inline 保证 header-only）
// ---------------------------------------------------------------------------

/// 生成 [0, 2^nbits) 均匀随机数。熵源 std::random_device 混合
/// std::mt19937_64，非加密安全。nbits 为负抛 invalid_argument。
inline Int randomBits(int nbits) {
    if (nbits < 0)
        throw std::invalid_argument("Int::randomBits: negative bit count");
    Int r;
    const int nlimbs = (nbits + 31) / 32;
    for (int i = 0; i < nlimbs; ++i) r.limbs.push_back(Int::rand32());
    const int rem = nbits % 32;
    if (rem) r.limbs.back() &= (1u << rem) - 1u;
    r.trim();
    return r;
}

/// 生成 [0, limit) 均匀随机数（拒绝采样）。limit <= 0 抛 invalid_argument。
inline Int randomBelow(const Int& limit) {
    if (limit.neg || limit.limbs.empty())
        throw std::invalid_argument("Int::randomBelow: limit must be positive");
    if (limit == 1) return Int();
    const int bits = Int::bitLength(limit.limbs);
    for (;;) {
        const Int r = randomBits(bits);
        if (r < limit) return r;
    }
}

#endif // INT_H
