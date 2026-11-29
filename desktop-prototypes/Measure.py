"""Measure the Windows prototypes and verify their UI acknowledgments."""

import argparse
import ctypes as c
from ctypes import wintypes as w
import datetime
import json
import math
import os
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile
import time
import uuid

ROOT = Path(__file__).resolve().parent
PROGRAMS = {name: ROOT / 'out' / name / ('Honor' + name + '.exe')
            for name in ('Win32', 'WinForms', 'WebView2')}
BENCH_MESSAGE = 0x8000 + 0x310
TOAST_MESSAGE = BENCH_MESSAGE + 1
MB = 1024 ** 2
kernel = c.WinDLL('kernel32', use_last_error=True)
user = c.WinDLL('user32', use_last_error=True)
psapi = c.WinDLL('psapi', use_last_error=True)


def bind(dll, name, result, *arguments):
    method = getattr(dll, name)
    method.restype = result
    method.argtypes = arguments
    return method


class ProcessEntry(c.Structure):
    _fields_ = [('size', w.DWORD), ('usage', w.DWORD), ('pid', w.DWORD),
                ('heap', c.c_size_t), ('module', w.DWORD), ('threads', w.DWORD),
                ('parent', w.DWORD), ('priority', w.LONG), ('flags', w.DWORD),
                ('exe', w.WCHAR * 260)]


class Memory(c.Structure):
    _fields_ = [('size', w.DWORD), ('faults', w.DWORD)] + [
        (name, c.c_size_t) for name in ('peakWorking', 'working', 'peakPaged', 'paged',
                                      'peakNonPaged', 'nonPaged', 'pagefile',
                                      'peakPagefile', 'private')]


WINDOW_CALLBACK = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
make_event = bind(kernel, 'CreateEventW', w.HANDLE, c.c_void_p, w.BOOL, w.BOOL, w.LPCWSTR)
close_handle = bind(kernel, 'CloseHandle', w.BOOL, w.HANDLE)
wait = bind(kernel, 'WaitForSingleObject', w.DWORD, w.HANDLE, w.DWORD)
snapshot = bind(kernel, 'CreateToolhelp32Snapshot', w.HANDLE, w.DWORD, w.DWORD)
process_first = bind(kernel, 'Process32FirstW', w.BOOL, w.HANDLE, c.POINTER(ProcessEntry))
process_next = bind(kernel, 'Process32NextW', w.BOOL, w.HANDLE, c.POINTER(ProcessEntry))
open_process = bind(kernel, 'OpenProcess', w.HANDLE, w.DWORD, w.BOOL, w.DWORD)
filetime_ptr = c.POINTER(c.c_uint64)
process_times = bind(kernel, 'GetProcessTimes', w.BOOL, w.HANDLE, *([filetime_ptr] * 4))
process_memory = bind(psapi, 'GetProcessMemoryInfo', w.BOOL, w.HANDLE, c.POINTER(Memory), w.DWORD)
enum_windows = bind(user, 'EnumWindows', w.BOOL, WINDOW_CALLBACK, w.LPARAM)
window_pid = bind(user, 'GetWindowThreadProcessId', w.DWORD, w.HWND, c.POINTER(w.DWORD))
window_title = bind(user, 'GetWindowTextW', c.c_int, w.HWND, w.LPWSTR, c.c_int)
post = bind(user, 'PostMessageW', w.BOOL, w.HWND, w.UINT, w.WPARAM, w.LPARAM)
get_property = bind(user, 'GetPropW', w.HANDLE, w.HWND, w.LPCWSTR)
visible = bind(user, 'IsWindowVisible', w.BOOL, w.HWND)
window_class = bind(user, 'GetClassNameW', c.c_int, w.HWND, w.LPWSTR, c.c_int)


def find_window(pid, candidate, class_name=None):
    target = []

    @WINDOW_CALLBACK
    def inspect_window(hwnd, _):
        owner = w.DWORD()
        window_pid(hwnd, c.byref(owner))
        if owner.value == pid:
            title = c.create_unicode_buffer(128)
            if class_name:
                window_class(hwnd, title, len(title))
                matched = title.value == class_name
            else:
                window_title(hwnd, title, len(title))
                matched = title.value == 'HONOR 硬件控制 · ' + candidate
                if candidate == 'Win32':
                    window_class(hwnd, title, len(title))
                    matched = title.value == 'HonorUiWin32'
            if matched:
                target.append(hwnd)
                return False
        return True

    enum_windows(inspect_window, 0)
    if not target:
        raise RuntimeError(f'{candidate} did not expose its main window')
    return target[0]


def process_tree(root, browser=None):
    handle = snapshot(2, 0)  # TH32CS_SNAPPROCESS
    if handle == c.c_void_p(-1).value:
        raise c.WinError(c.get_last_error())
    try:
        entry = ProcessEntry(size=c.sizeof(ProcessEntry))
        result = process_first(handle, c.byref(entry))
        parents = {}
        while result:
            parents[entry.pid] = entry.parent
            result = process_next(handle, c.byref(entry))
    finally:
        close_handle(handle)
    included = {root}
    if browser:
        if browser not in parents:
            raise RuntimeError('Missing WebView2 browser process in snapshot')
        included.add(browser)
    while True:
        children = {pid for pid, parent in parents.items() if parent in included}
        if children <= included:
            return included
        included.update(children)


def metrics(pids):
    values = {}
    for pid in sorted(pids):
        handle = open_process(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            raise c.WinError(c.get_last_error())
        try:
            memory = Memory(size=c.sizeof(Memory))
            if not process_memory(handle, c.byref(memory), memory.size):
                raise c.WinError(c.get_last_error())
            times = [c.c_uint64() for _ in range(4)]
            if not process_times(handle, *(c.byref(value) for value in times)):
                raise c.WinError(c.get_last_error())
            values[pid] = (memory.private, memory.working, times[2].value + times[3].value)
        finally:
            close_handle(handle)
    return values


def once(name, profile, settle_seconds, idle_seconds):
    token = uuid.uuid4().hex
    channel = 'Local\\HonorUi-' + token
    env = {**os.environ, 'HONOR_UI_BENCH_PROFILE': str(profile)}
    ready = make_event(None, False, False, channel + '-ready')
    done = make_event(None, False, False, channel + '-done')
    process = hwnd = browser = None
    logs = tempfile.TemporaryFile()
    try:
        if not ready or not done:
            raise c.WinError(c.get_last_error())
        start = time.perf_counter()
        process = subprocess.Popen([str(PROGRAMS[name]), '--bench', token], env=env, stderr=logs)
        for _ in range(300):
            if wait(ready, 50) == 0:
                break
            if process.poll() is not None:
                logs.seek(0)
                raise RuntimeError(f'{name} exited before ready ({process.returncode}): {logs.read().decode(errors="replace")}')
        else:
            logs.seek(0)
            raise RuntimeError(f'{name} timed out before first render: {logs.read().decode(errors="replace")}')
        startup = (time.perf_counter() - start) * 1000
        hwnd = find_window(process.pid, name)
        if name == 'WebView2':
            browser = get_property(hwnd, 'HonorUi.Browser')
            if not browser:
                raise RuntimeError('WebView2 process group is unavailable')

        def action(code, row_count, charge):
            before = time.perf_counter()
            if not post(hwnd, BENCH_MESSAGE, code, 0) or wait(done, 4000) != 0:
                raise RuntimeError(f'{name} timed out on action {code}')
            elapsed = (time.perf_counter() - before) * 1000
            actual = (get_property(hwnd, 'HonorUi.Rows'), get_property(hwnd, 'HonorUi.Charge'))
            if actual != (row_count, charge):
                raise RuntimeError(f'{name} did not confirm UI state on action {code}: {actual}')
            return elapsed

        battery_rows, performance_rows = (2, 17) if name == 'Win32' else (3, 31)
        action(2, performance_rows, 1)
        action(1, battery_rows, 1)
        navigation = []
        for _ in range(20):
            navigation.extend((action(2, performance_rows, 1), action(1, battery_rows, 1)))
        apply = []
        for _ in range(12):
            apply.append(action(101, battery_rows, 2))
            action(102, battery_rows, 1)
        action(2, performance_rows, 1)
        time.sleep(settle_seconds)
        before = metrics(process_tree(process.pid, browser))
        idle_start = time.perf_counter()
        time.sleep(idle_seconds)
        after = metrics(process_tree(process.pid, browser))
        idle_elapsed = time.perf_counter() - idle_start
        if before.keys() != after.keys():
            raise RuntimeError(f'{name} process group changed during idle measurement')
        cpu_ms = sum(after[pid][2] - before[pid][2] for pid in before) / 10000
        result = {'startup_ms': startup, 'private_mib': sum(row[0] for row in after.values()) / MB,
                'working_mib': sum(row[1] for row in after.values()) / MB,
                'processes': len(after), 'idle_cpu_ms': cpu_ms, 'idle_wall_ms': idle_elapsed * 1000,
                'navigation_ms': navigation, 'apply_ms': apply}
        if name == 'Win32':
            toast_times = []
            for _ in range(21):
                started = time.perf_counter()
                if not post(hwnd, TOAST_MESSAGE, 0, 0) or wait(done, 4000) != 0:
                    raise RuntimeError('Win32 toast timed out')
                toast_times.append((time.perf_counter() - started) * 1000)
                if not visible(find_window(process.pid, name, 'HonorNativeToast')):
                    raise RuntimeError('Win32 toast was not visible after drawing')
            popup_memory = metrics({process.pid})[process.pid]
            result['toast_private_mib'] = popup_memory[0] / MB
            result['toast_first_ms'] = toast_times[0]
            result['toast_repeat_ms'] = toast_times[1:]
        return result
    finally:
        if process is not None and process.poll() is None:
            if hwnd:
                post(hwnd, 0x10, 0, 0)  # WM_CLOSE
            try:
                process.wait(timeout=7)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=5)
        if browser:
            browser_handle = open_process(0x100000, False, browser)  # SYNCHRONIZE
            if browser_handle:
                try:
                    wait(browser_handle, 4000)
                finally:
                    close_handle(browser_handle)
        if ready:
            close_handle(ready)
        if done:
            close_handle(done)
        logs.close()


def percentile(values, proportion):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(proportion * len(ordered)) - 1)]


def summarize(values):
    output = {key: statistics.median(sample[key] for sample in values)
              for key in ('startup_ms', 'private_mib', 'working_mib', 'processes', 'idle_cpu_ms')}
    output['startup_max_ms'] = max(sample['startup_ms'] for sample in values)
    for action in ('navigation', 'apply'):
        times = [value for sample in values for value in sample[action + '_ms']]
        output[action + '_median_ms'] = statistics.median(times)
        output[action + '_p95_ms'] = percentile(times, 0.95)
    output['idle_cpu_percent_one_cpu'] = statistics.median(
        100 * sample['idle_cpu_ms'] / sample['idle_wall_ms'] for sample in values)
    if 'toast_first_ms' in values[0]:
        output['toast_first_ms'] = statistics.median(sample['toast_first_ms'] for sample in values)
        output['toast_repeat_p95_ms'] = percentile(
            [value for sample in values for value in sample['toast_repeat_ms']], 0.95)
        output['toast_private_delta_mib'] = statistics.median(
            sample['toast_private_mib'] - sample['private_mib'] for sample in values)
    return {key: round(value, 3) for key, value in output.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rounds', type=int, default=5)
    parser.add_argument('--idle-seconds', type=float, default=2.5)
    parser.add_argument('--settle-seconds', type=float, default=0.55)
    parser.add_argument('--skip-warmup', action='store_true')
    parser.add_argument('--candidate', action='append', choices=PROGRAMS)
    parser.add_argument('--output', type=Path, default=ROOT / 'benchmark-results.json')
    args = parser.parse_args()
    if not 1 <= args.rounds <= 30 or not 0.2 <= args.idle_seconds <= 15:
        parser.error('Choose 1–30 rounds and 0.2–15 idle seconds.')
    if not 0 <= args.settle_seconds <= 30:
        parser.error('Choose 0–30 settling seconds.')
    names = list(dict.fromkeys(args.candidate or PROGRAMS))
    for executable in (PROGRAMS[name] for name in names):
        if not executable.is_file():
            parser.error(f'Build the prototypes first: {executable.name} is missing.')
    raw = {name: [] for name in names}
    first = {}
    with tempfile.TemporaryDirectory(prefix='HonorUiMeasure-') as directory:
        profile = Path(directory) / 'Profile'
        for attempt in range(1 if args.skip_warmup else 0, args.rounds + 1):
            start = attempt % len(names)
            for name in names[start:] + names[:start]:
                sample = once(name, profile, args.settle_seconds, args.idle_seconds)
                if attempt == 0:
                    first[name] = sample
                else:
                    raw[name].append(sample)
                print(f'{attempt}/{args.rounds} {name:8} startup={sample["startup_ms"]:7.1f} ms '
                      f'private={sample["private_mib"]:6.1f} MiB processes={sample["processes"]}', flush=True)
    report = {'timestamp': datetime.datetime.now().astimezone().isoformat(), 'windows': platform.version(),
              'logical_processors': os.cpu_count(), 'rounds': args.rounds, 'idle_seconds': args.idle_seconds,
              'settle_seconds': args.settle_seconds,
              'operation_scope': 'UI state confirmation after control updates, excluding screen presentation and hardware I/O. '
                                 'Win32 uses the redesigned UI with 2 battery rows and 17 performance rows for the selected power source.',
              'first_launch': first, 'summary': {name: summarize(values) for name, values in raw.items()}, 'samples': raw}
    args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report['summary'], ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
