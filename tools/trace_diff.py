"""Compares two per-frame state traces (wwf_engine --trace): exit 0 if equal, else prints the first differing frame.

    python trace_diff.py A.trace B.trace
"""
import sys


def load(path):
    with open(path) as f:
        return [line.split() for line in f if line.strip()]


def main():
    a, b = load(sys.argv[1]), load(sys.argv[2])
    for ra, rb in zip(a, b):
        if ra != rb:
            print(f"DIVERGED at frame {ra[0]}: {ra[1]} != {rb[1]}")
            return 1
    if len(a) != len(b):
        print(f"DIVERGED: lengths {len(a)} != {len(b)} frames")
        return 1
    print(f"identical: {len(a)} frames")
    return 0


if __name__ == "__main__":
    sys.exit(main())
