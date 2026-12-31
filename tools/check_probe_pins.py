#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""探针计数钉一致性检查。

计数钉散在三处靠人同步必然漏(已漂移三次):
  - unit_test/ci/probe_suite.sh 的 has "<name>: OK (N checks, ...)"
  - .github/workflows/protocol-regression.yml 注释里的「计数钉 N」
  - unit_test/README.md 表格行里的 "(N checks)"
本脚本以 probe_suite.sh 为准,逐项比对另外两处,任一不一致退出 1。

用法: python3 tools/check_probe_pins.py [仓库根目录]
"""
import re
import sys
from pathlib import Path

SUITE_PIN = re.compile(r'(\w+): OK \((\d+) checks')
WORKFLOW_PIN = re.compile(r'#\s*([\w-]+):.*计数钉\s*(\d+)')
README_COUNT = re.compile(r'\((\d+) checks\)')


def normalize(name: str) -> str:
    """toolbar-serial / toolbar_serial_probe -> toolbar_serial"""
    name = name.replace('-', '_')
    if name.endswith('_probe'):
        name = name[:-len('_probe')]
    return name


def main() -> int:
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    suite = root / 'unit_test/ci/probe_suite.sh'
    workflow = root / '.github/workflows/protocol-regression.yml'
    readme = root / 'unit_test/README.md'

    pins = {}
    errors = []
    for m in SUITE_PIN.finditer(suite.read_text(encoding='utf-8')):
        name, count = normalize(m.group(1)), int(m.group(2))
        if name in pins and pins[name] != count:
            errors.append(f'probe_suite.sh 内 {name} 计数钉自相矛盾: '
                          f'{pins[name]} vs {count}')
        pins[name] = count
    if not pins:
        errors.append('probe_suite.sh 未抽到任何计数钉,正则或文件已变')

    for m in WORKFLOW_PIN.finditer(workflow.read_text(encoding='utf-8')):
        name, count = normalize(m.group(1)), int(m.group(2))
        if name not in pins:
            errors.append(f'workflow 计数钉 {name}={count} 在 probe_suite.sh 无对应项')
        elif pins[name] != count:
            errors.append(f'workflow 计数钉 {name}={count},'
                          f'probe_suite.sh 为 {pins[name]}')

    for line in readme.read_text(encoding='utf-8').splitlines():
        if not line.startswith('|'):
            continue
        cells = [c.strip() for c in line.strip().strip('|').split('|')]
        if not cells:
            continue
        name = normalize(cells[0].split('/')[-1])
        if name not in pins:
            continue
        for m in README_COUNT.finditer(line):
            if int(m.group(1)) != pins[name]:
                errors.append(f'unit_test/README.md {name} 写 {m.group(1)} checks,'
                              f'probe_suite.sh 为 {pins[name]}')

    if errors:
        for e in errors:
            print(f'FAIL {e}')
        return 1
    print(f'probe pins OK ({len(pins)} pins consistent)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
