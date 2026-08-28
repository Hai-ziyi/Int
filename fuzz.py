#!/usr/bin/env python3
# fuzz.py — 用 Python 任意精度整数做黄金基准，对拍 Int 类的大数除法与补码位运算。
# Python int 本身即无限精度二进制补码，& | ^ ~ << >> 语义与 C++ 无限补码一致。
import random
import subprocess
import sys

DRIVER = "fuzz_driver.exe"

def trunc_div(a, b):
    q = abs(a) // abs(b)
    if (a < 0) != (b < 0):
        q = -q
    return q

def trunc_mod(a, b):
    return a - trunc_div(a, b) * b

def gen_big(rng, bits):
    """返回 (-2^bits, 2^bits) 内随机整数（允许负）。"""
    v = rng.getrandbits(bits)
    if rng.random() < 0.5:
        v = -v
    return v

def gen_nonzero(rng, bits):
    v = gen_big(rng, bits)
    while v == 0:
        v = gen_big(rng, bits)
    return v

def run_driver(cases):
    """cases: list of (op, a, b[, m]) 字符串；返回输出行列表。"""
    lines = []
    for c in cases:
        if c[0] == "not":
            lines.append(f"not {c[1]}")
        elif c[0] == "powmod":
            lines.append(f"powmod {c[1]} {c[2]} {c[3]}")
        else:
            lines.append(f"{c[0]} {c[1]} {c[2]}")
    text = "\n".join(lines) + "\n"
    p = subprocess.run([DRIVER], input=text, capture_output=True, text=True)
    return p.stdout.splitlines()

def check(name, cases, gold_fn):
    """cases: list of tuple 传给 run_driver；gold_fn(case) -> 期望字符串。"""
    got = run_driver(cases)
    assert len(got) == len(cases), f"{name}: 输出行数 {len(got)} != 用例数 {len(cases)}"
    bad = 0
    for i, (c, g) in enumerate(zip(cases, got)):
        expect = str(gold_fn(c))
        if g != expect:
            bad += 1
            if bad <= 10:
                print(f"  MISMATCH {name} case#{i}: op={c[0]} got={g} expect={expect}")
    print(f"[{name}] {len(cases)} cases, {bad} mismatch(es)")
    return bad

def main():
    rng = random.Random(20260828)
    total_bad = 0

    # ---- 1. 大数除法（多 limb 除数，含负数组合），Knuth D 主战场 ----
    cases = []
    for _ in range(4000):
        a = gen_big(rng, rng.randint(200, 2000))          # 60~600 位十进制
        b = gen_nonzero(rng, rng.randint(200, 1500))      # 60~450 位十进制
        op = rng.choice(["div", "mod", "fdiv", "fmod"])
        cases.append((op, str(a), str(b)))
    def div_gold(c):
        op, a, b = c[0], int(c[1]), int(c[2])
        if op == "div":  return trunc_div(a, b)
        if op == "mod":  return trunc_mod(a, b)
        if op == "fdiv": return a // b
        if op == "fmod": return a % b
    total_bad += check("big_div", cases, div_gold)

    # ---- 2. 大数位运算（补码语义，含负数）----
    cases = []
    for _ in range(4000):
        a = gen_big(rng, rng.randint(200, 2000))
        b = gen_big(rng, rng.randint(200, 2000))
        op = rng.choice(["and", "or", "xor"])
        cases.append((op, str(a), str(b)))
    def bit_gold(c):
        op, a, b = c[0], int(c[1]), int(c[2])
        if op == "and": return a & b
        if op == "or":  return a | b
        if op == "xor": return a ^ b
    total_bad += check("big_bitwise", cases, bit_gold)

    # ---- 3. 按位取反（含 0 与负数）----
    cases = []
    for _ in range(2000):
        a = gen_big(rng, rng.randint(1, 2000))
        cases.append(("not", str(a)))
    def not_gold(c):
        return ~int(c[1])
    total_bad += check("big_not", cases, not_gold)

    # ---- 4. 移位（含负数算术右移、跨 limb 移位）----
    cases = []
    for _ in range(4000):
        a = gen_big(rng, rng.randint(100, 1500))
        n = rng.randint(0, 500)
        op = rng.choice(["shl", "shr"])
        cases.append((op, str(a), str(n)))
    def shift_gold(c):
        op, a, n = c[0], int(c[1]), int(c[2])
        if op == "shl": return a << n
        if op == "shr": return a >> n
    total_bad += check("big_shift", cases, shift_gold)

    # ---- 5. 模幂（大指数、正模；base 可负，与 Python pow 对拍）----
    cases = []
    for _ in range(400):
        base = gen_big(rng, rng.randint(50, 400))
        exp  = rng.getrandbits(rng.randint(30, 500))
        mod  = rng.getrandbits(rng.randint(50, 400)) or 1   # 正模（工业级 powMod 约定）
        cases.append(("powmod", str(base), str(exp), str(mod)))
    def powmod_gold(c):
        return pow(int(c[1]), int(c[2]), int(c[3]))
    total_bad += check("powmod", cases, powmod_gold)

    print()
    if total_bad == 0:
        print("ALL FUZZ CHECKS PASSED")
        return 0
    print(f"TOTAL {total_bad} MISMATCH(ES)")
    return 1

if __name__ == "__main__":
    sys.exit(main())
