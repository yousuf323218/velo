#!/usr/bin/env python3
"""
Velo v0.1 - Transpiler / Interpreter
Velo onno kono language er moto na - karon:
  - kono English keyword nai: if/for/while/print/def/return/let/var - sob banned
  - kono `=` nai, kono `;` nai, kono `{ }` nai, kono `()` call nai
  - assignment ulto: value -> variable (data flow er moto)
  - block holo rasta: >>> dhoka, <<< ber howa
  - bool holo ha / na, loop holo inclusive (1 theke 5 mane 1,2,3,4,5)
  - function call holo ! diye: jog! 5, 3
Usage:
  python3 velo.py examples/hello.velo
  python3 velo.py examples/hello.velo --show-py
"""
import re
import sys

def expr_to_py(expr: str) -> str:
    expr = expr.strip()
    if not expr:
        return expr
    # string literal gulo ke protect kori, jate vitore ha/na bodle na jay
    parts = re.split(r'("(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\')', expr)
    out_parts = []
    for i, p in enumerate(parts):
        if i % 2 == 1:  # string literal
            out_parts.append(p)
            continue
        # function call: name! args  ->  name(args)
        # v0.1 e call sobsomoy expression er sheshe thake
        m = re.search(r'\b([A-Za-z_][A-Za-z0-9_]*)\!\s*(.+)$', p)
        if m:
            fname, args = m.group(1), m.group(2).strip()
            # args er vitore aro call thakle simple bhabe handle kori na - v0.1 limit
            p = p[:m.start()] + f"{fname}({args})"
        p = re.sub(r'\bha\b', 'True', p)
        p = re.sub(r'\bna\b', 'False', p)
        p = re.sub(r'\bebong\b', 'and', p)
        p = re.sub(r'\bathoba\b', 'or', p)
        p = re.sub(r'\bnoy\b', 'not', p)
        out_parts.append(p)
    return ''.join(out_parts)

def translate(lines):
    py_lines = []
    indent = 0
    for lineno, raw in enumerate(lines, 1):
        line = raw.strip()
        if not line:
            continue
        if line.startswith('~~'):
            continue  # comment
        if line == 'velo' or line == 'stop':
            continue
        if line == '<<<':
            indent = max(0, indent - 1)
            continue
        # <<< nahole >>>  /  <<< nahole jodi ... >>>
        if line.startswith('<<<'):
            indent = max(0, indent - 1)
            rest = line[3:].strip()
            if rest.endswith('>>>'):
                rest = rest[:-3].strip()
            if not rest:
                continue
            line = rest  # ekhon nahole / nahole jodi hishebe process hobe
            # niche block-opener logic e jabe, kintu >>> already sorano
            # tai ekhane direct translate kori
            py = translate_header(line, lineno)
            py_lines.append('    ' * indent + py)
            indent += 1
            continue

        is_block = False
        if line.endswith('>>>'):
            is_block = True
            line = line[:-3].strip()

        py = translate_line(line, lineno)
        py_lines.append('    ' * indent + py)
        if is_block:
            indent += 1
    return '\n'.join(py_lines)

def translate_header(line, lineno):
    # jodi / nahole / nahole jodi / ghuro / kaj
    if line == 'nahole':
        return 'else:'
    if line.startswith('nahole jodi '):
        return f"elif {expr_to_py(line[len('nahole jodi '):])}:"
    if line.startswith('jodi '):
        return f"if {expr_to_py(line[5:] )}:"
    if line.startswith('ghuro '):
        return translate_ghuro(line, lineno)
    if line.startswith('kaj '):
        rest = line[4:].strip()
        if not rest:
            raise ValueError(f"Line {lineno}: kaj er nam nai")
        parts = rest.split()
        return f"def {parts[0]}({', '.join(parts[1:])}):"
    raise ValueError(f"Line {lineno}: block khulte ei line ta bujhte parlam na: {line}")

def translate_ghuro(line, lineno):
    # ghuro i 1 theke 5   -> for i in range(1, 6):  (inclusive)
    # ghuro x talika theke -> for x in talika:
    # ghuro boyos < 10    -> while boyos < 10:
    rest = line[6:].strip()
    m = re.match(r'^([A-Za-z_][A-Za-z0-9_]*)\s+(.+?)\s+theke\s+(.+)$', rest)
    if m:
        var, start, end = m.group(1), m.group(2).strip(), m.group(3).strip()
        # jodi end ekta variable/list hoy tahole for-in, ar number/expr hole range
        if re.match(r'^[A-Za-z_][A-Za-z0-9_]*$', end) and start in ('talika',):
            return f"for {var} in {end}:"
        # start ta jodi list hoy
        if start == 'talika':
            return f"for {var} in {end}:"
        return f"for {var} in range({expr_to_py(start)}, {expr_to_py(end)} + 1):"
    # ghuro i talika theke  (talika variable er namer pore)
    m2 = re.match(r'^([A-Za-z_][A-Za-z0-9_]*)\s+([A-Za-z_][A-Za-z0-9_]*)\s+theke$', rest)
    if m2:
        return f"for {m2.group(1)} in {m2.group(2)}:"
    return f"while {expr_to_py(rest)}:"

def translate_line(line, lineno):
    # block header gulo
    if line == 'nahole' or line.startswith('jodi ') or line.startswith('nahole jodi ') or line.startswith('ghuro ') or line.startswith('kaj '):
        return translate_header(line, lineno)

    if line == 'thamo':
        return 'break'
    if line == 'egiye':
        return 'continue'
    if line.startswith('dao '):
        return f"return {expr_to_py(line[4:])}"
    if line.startswith('dao'):
        return 'return'
    if line.startswith('bolo '):
        return f"print({expr_to_py(line[5:])})"
    if line == 'bolo':
        return 'print()'
    if line.startswith('nao '):
        rest = line[4:].strip()
        if ' -> ' in rest:
            var, prompt = rest.split(' -> ', 1)
            return f"{var.strip()} = input({expr_to_py(prompt.strip())})"
        return f"{rest} = input()"
    if line.startswith('rakho '):
        rest = line[6:].strip()
        if ' -> ' not in rest:
            raise ValueError(f"Line {lineno}: rakho te -> lagbe: {line}")
        left, right = rest.split(' -> ', 1)
        left = left.strip()
        # rakho nam: kotha  -> nam
        name = left.split(':')[0].strip()
        return f"{name} = {expr_to_py(right.strip())}"
    # sadharon arrow assignment:  expr -> var
    if ' -> ' in line:
        left, right = line.split(' -> ', 1)
        var = right.strip()
        if not re.match(r'^[A-Za-z_][A-Za-z0-9_]*$', var):
            raise ValueError(f"Line {lineno}: -> er dan dike shudhu ekta nam hote hobe: {line}")
        return f"{var} = {expr_to_py(left.strip())}"
    # ekok expression statement, jemon: jog! 5, 3
    return expr_to_py(line)

def main():
    if len(sys.argv) < 2:
        print("Bebohar: python3 velo.py <file.velo> [--show-py]")
        print("Udahoron: python3 velo.py examples/hello.velo")
        sys.exit(1)
    path = sys.argv[1]
    show_py = '--show-py' in sys.argv
    try:
        with open(path, encoding='utf-8') as f:
            lines = f.readlines()
    except FileNotFoundError:
        print(f"Velo file pai nai: {path}")
        sys.exit(1)
    try:
        py_code = translate(lines)
    except ValueError as e:
        print(f"Velo vul: {e}")
        sys.exit(1)
    if show_py:
        print("~~ Velo theke Python e onubad ~~")
        print(py_code)
        print("~~ Cholche ~~")
    try:
        exec(compile(py_code, path, 'exec'), {'__name__': '__main__'})
    except Exception as e:
        print(f"Chalate giye vul: {type(e).__name__}: {e}")
        sys.exit(1)

if __name__ == '__main__':
    main()
