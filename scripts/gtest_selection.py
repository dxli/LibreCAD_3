"""Strict GoogleTest discovery and execution records shared by renderer checks."""

import re
import xml.etree.ElementTree as ET


def without_application_banner(data):
    """Remove the LibreCAD version line printed before GoogleTest discovery."""
    return re.sub(br'^LibreCAD v[^\r\n]+\r?\n', b'', data, count=1)


def gtest_discovery(data):
    """Parse bounded GoogleTest discovery, preserving every compiled test ID."""
    if len(data) > 2 * 1024 * 1024:
        raise ValueError('Oversized GTest discovery')
    suite, tests = '', []
    for raw in data.decode('utf-8').splitlines():
        line = raw.split('#', 1)[0].rstrip()
        if not line:
            continue
        if re.fullmatch(r'[A-Za-z_][A-Za-z0-9_/]*\.', line):
            suite = line
        elif suite and re.fullmatch(r'  [A-Za-z_][A-Za-z0-9_/]*', line):
            tests.append(suite + line.strip())
        else:
            raise ValueError('Malformed GTest discovery')
    if not tests or len(tests) != len(set(tests)) or any('DISABLED_' in n for n in tests):
        raise ValueError('Empty, duplicate or disabled GTest discovery')
    return sorted(tests)


def gtest_results(data, discovered):
    if len(data) > 8 * 1024 * 1024 or b'<!' in data:
        raise ValueError('Oversized/DTD GTest XML')
    try:
        root = ET.fromstring(data)
    except ET.ParseError as error:
        raise ValueError('Malformed GTest XML') from error
    if (root.tag != 'testsuites' or root.get('tests') != str(len(discovered)) or
            any(root.get(k) != '0' for k in ('failures', 'disabled', 'errors'))):
        raise ValueError('GTest XML totals differ or report failure')
    tests = {}
    for suite in root:
        if (suite.tag != 'testsuite' or suite.get('tests') != str(len(suite.findall('testcase'))) or
                any(suite.get(k) != '0' for k in ('failures', 'disabled', 'skipped', 'errors'))):
            raise ValueError('GTest suite failed, skipped or has inconsistent totals')
        for test in suite.findall('testcase'):
            name = test.get('classname', '') + '.' + test.get('name', '')
            if (name in tests or test.get('classname') != suite.get('name') or
                    test.get('status') != 'run' or test.get('result') != 'completed' or
                    any(test.findall(k) for k in ('failure', 'error', 'skipped'))):
                raise ValueError('Duplicate, failed, skipped or incomplete GTest')
            properties = test.findall('properties/property')
            values = {p.get('name'):p.get('value') for p in properties}
            if len(values) != len(properties) or None in values or None in values.values():
                raise ValueError('Duplicate/invalid GTest properties')
            tests[name] = values
    if sorted(tests) != discovered:
        raise ValueError('GTest discovery/execution ID mismatch')
    return tests


def selected_ids(data, expected):
    """Require the filtered listing to contain exactly the reviewed test IDs."""
    expected = list(expected)
    if (not expected or len(expected) != len(set(expected)) or
            any(not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_/]*\.[A-Za-z_][A-Za-z0-9_/]*', n)
                or 'DISABLED_' in n for n in expected)):
        raise ValueError('Invalid or duplicate required GTest IDs')
    found = gtest_discovery(data)
    if found != sorted(expected):
        raise ValueError('Filtered GTest discovery differs from required IDs')
    return found


def selected_results(discovery, xml, expected):
    found = selected_ids(discovery, expected)
    return gtest_results(xml, found)
