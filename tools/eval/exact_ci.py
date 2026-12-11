"""Exact (Clopper-Pearson) 95% interval for k successes in n, by bisection on the binomial tail.
usage: python3 -I tools/eval/exact_ci.py K N"""
import math
import sys


def tail_ge(k, n, p):
    return sum(math.comb(n, i) * p ** i * (1 - p) ** (n - i) for i in range(k, n + 1))


def solve(f, target):
    lo, hi = 0.0, 1.0
    for _ in range(100):
        mid = (lo + hi) / 2
        if f(mid) < target:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / 2


def exact_ci(k, n, a=0.05):
    lower = 0.0 if k == 0 else solve(lambda p: tail_ge(k, n, p), a / 2)
    upper = 1.0 if k == n else solve(lambda p: -(1 - tail_ge(k + 1, n, p)), -a / 2)
    return lower, upper


if __name__ == "__main__":
    k, n = int(sys.argv[1]), int(sys.argv[2])
    lo, hi = exact_ci(k, n)
    print(f"{k}/{n} = {100 * k / n:.1f}%  95% CI {100 * lo:.1f}-{100 * hi:.1f}%")
