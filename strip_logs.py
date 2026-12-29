#!/usr/bin/env python3
"""Remove every IOLog(...) call from the PS2 sources without changing any logic.
Each call expression (including multi-line calls) is replaced by (void)0,
keeping the original trailing semicolon. Comments and string literals are skipped.
"""
import os
import sys

CPP_FILES = [
    "VoodooPS2Controller/VoodooPS2Controller.cpp",
    "VoodooPS2Controller/AppleACPIPS2Nub.cpp",
    "VoodooPS2Controller/ApplePS2Device.cpp",
    "VoodooPS2Controller/ApplePS2KeyboardDevice.cpp",
    "VoodooPS2Controller/ApplePS2MouseDevice.cpp",
    "VoodooPS2Keyboard/VoodooPS2Keyboard.cpp",
]


def strip_calls(src):
    out = []
    i = 0
    n = len(src)
    removed = 0
    while i < n:
        c = src[i]
        # line comment
        if c == '/' and i + 1 < n and src[i + 1] == '/':
            j = src.find('\n', i)
            if j < 0:
                j = n
            out.append(src[i:j])
            i = j
            continue
        # block comment
        if c == '/' and i + 1 < n and src[i + 1] == '*':
            j = src.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(src[i:j])
            i = j
            continue
        # string / char literal
        if c in ('"', "'"):
            q = c
            j = i + 1
            while j < n:
                if src[j] == '\\':
                    j += 2
                    continue
                if src[j] == q:
                    j += 1
                    break
                j += 1
            out.append(src[i:j])
            i = j
            continue
        # identifier IOLog followed by '('
        if (c == 'I' and src.startswith('IOLog', i)
                and (i == 0 or not (src[i - 1].isalnum() or src[i - 1] == '_'))
                and (i + 5 >= n or not (src[i + 5].isalnum() or src[i + 5] == '_'))):
            j = i + 5
            while j < n and src[j].isspace():
                j += 1
            if j < n and src[j] == '(':
                depth = 0
                k = j
                while k < n:
                    ch = src[k]
                    if ch in ('"', "'"):
                        q = ch
                        k += 1
                        while k < n:
                            if src[k] == '\\':
                                k += 2
                                continue
                            if src[k] == q:
                                k += 1
                                break
                            k += 1
                        continue
                    if ch == '/' and k + 1 < n and src[k + 1] == '/':
                        k = src.find('\n', k)
                        if k < 0:
                            k = n
                        continue
                    if ch == '/' and k + 1 < n and src[k + 1] == '*':
                        z = src.find('*/', k + 2)
                        k = n if z < 0 else z + 2
                        continue
                    if ch == '(':
                        depth += 1
                    elif ch == ')':
                        depth -= 1
                        if depth == 0:
                            k += 1
                            break
                    k += 1
                assert depth == 0, "unbalanced IOLog call"
                # consume trailing whitespace up to semicolon (keep semicolon)
                m = k
                while m < n and src[m] in ' \t\r\n':
                    m += 1
                assert m < n and src[m] == ';', f"missing semicolon after IOLog at {i}"
                out.append('(void)0')
                i = m  # leave ';' to be emitted normally
                removed += 1
                continue
        out.append(c)
        i += 1
    return ''.join(out), removed


def main():
    total = 0
    for rel in CPP_FILES:
        assert os.path.isfile(rel), f"missing {rel}"
        s = open(rel, encoding='utf-8', errors='surrogateescape').read()
        new, cnt = strip_calls(s)
        open(rel, 'w', encoding='utf-8', errors='surrogateescape').write(new)
        print(f"{rel}: removed {cnt} IOLog calls")
        total += cnt
    print("total removed:", total)


if __name__ == "__main__":
    main()
