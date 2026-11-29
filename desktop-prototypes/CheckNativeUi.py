"""Exercise the Win32 demo through its real controls and capture its windows."""

import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

from PIL import Image

import Measure as m

root = Path(__file__).resolve().parent
out = root / 'out'
g = m.user
bind = m.bind
send = bind(g, 'SendMessageW', c.c_ssize_t, w.HWND, w.UINT, w.WPARAM, w.LPARAM)
children = bind(g, 'EnumChildWindows', w.BOOL, w.HWND, m.WINDOW_CALLBACK, w.LPARAM)
enabled = bind(g, 'IsWindowEnabled', w.BOOL, w.HWND)
rectangle = bind(g, 'GetWindowRect', w.BOOL, w.HWND, c.POINTER(w.RECT))
foreground = bind(g, 'GetForegroundWindow', w.HWND)
bring_forward = bind(g, 'SetForegroundWindow', w.BOOL, w.HWND)
set_awareness = bind(g, 'SetProcessDpiAwarenessContext', w.BOOL, c.c_void_p)
window_valid = bind(g, 'IsWindow', w.BOOL, w.HWND)
style = bind(g, 'GetWindowLongPtrW', c.c_ssize_t, w.HWND, c.c_int)
get_layer = bind(g, 'GetLayeredWindowAttributes', w.BOOL, w.HWND,
                 c.POINTER(w.DWORD), c.POINTER(w.BYTE), c.POINTER(w.DWORD))
capture_window = bind(g, 'PrintWindow', w.BOOL, w.HWND, w.HDC, w.UINT)
gdi = c.WinDLL('gdi32', use_last_error=True)
make_dc = bind(gdi, 'CreateCompatibleDC', w.HDC, w.HDC)
destroy_dc = bind(gdi, 'DeleteDC', w.BOOL, w.HDC)
select_object = bind(gdi, 'SelectObject', w.HANDLE, w.HDC, w.HANDLE)
delete_object = bind(gdi, 'DeleteObject', w.BOOL, w.HANDLE)


class BitmapInfo(c.Structure):
    _fields_ = [('size', w.DWORD), ('width', w.LONG), ('height', w.LONG),
                ('planes', w.WORD), ('bit_count', w.WORD), ('compression', w.DWORD),
                ('image_size', w.DWORD), ('x_resolution', w.LONG), ('y_resolution', w.LONG),
                ('colors_used', w.DWORD), ('important_colors', w.DWORD), ('color', w.DWORD)]


make_dib = bind(gdi, 'CreateDIBSection', w.HBITMAP, w.HDC, c.POINTER(BitmapInfo),
                w.UINT, c.POINTER(c.c_void_p), w.HANDLE, w.DWORD)


class ScrollInfo(c.Structure):
    _fields_ = [('size', w.UINT), ('mask', w.UINT), ('min', c.c_int), ('max', c.c_int),
                ('page', w.UINT), ('position', c.c_int), ('track', c.c_int)]


get_scroll = bind(g, 'GetScrollInfo', w.BOOL, w.HWND, c.c_int, c.POINTER(ScrollInfo))


def until(find, description, timeout=4):
    stop = time.monotonic() + timeout
    while time.monotonic() < stop:
        result = find()
        if result:
            return result
        time.sleep(.035)
    raise AssertionError(description)


def top(pid, cls):
    try:
        return m.find_window(pid, 'Win32', cls)
    except RuntimeError:
        return None


def named(hwnd):
    text = c.create_unicode_buffer(512)
    send(hwnd, 0x000D, len(text), c.addressof(text))
    return text.value


def kind(hwnd):
    name = c.create_unicode_buffer(128)
    m.window_class(hwnd, name, len(name))
    return name.value


def control(parent, *, title=None, cls=None, must_be_visible=True):
    found = []

    @m.WINDOW_CALLBACK
    def inspect(hwnd, _):
        if ((not must_be_visible or m.visible(hwnd)) and (cls is None or kind(hwnd) == cls)
                and (title is None or named(hwnd) == title)):
            found.append(hwnd)
            return False
        return True

    children(parent, inspect, 0)
    return found[0] if found else None


def click(parent, label):
    button = until(lambda: control(parent, title=label, cls='Button'), f'Button {label!r} not found')
    assert enabled(button), f'{label!r} is disabled'
    send(button, 0x00F5, 0, 0)  # BM_CLICK
    return button


def scroll_state(pane):
    si = ScrollInfo(size=c.sizeof(ScrollInfo), mask=7)
    bar = control(pane, cls='ScrollBar', must_be_visible=False)
    assert get_scroll(bar, 2, c.byref(si))
    return si.position, si.max, si.page


def edit(hwnd, value):
    text = c.create_unicode_buffer(value)
    send(hwnd, 0x000C, 0, c.addressof(text))


def opacity(hwnd):
    alpha = w.BYTE()
    assert get_layer(hwnd, None, c.byref(alpha), None)
    return alpha.value


def capture(hwnd, name):
    rect = w.RECT()
    assert rectangle(hwnd, c.byref(rect))
    width, height = rect.right - rect.left, rect.bottom - rect.top
    info = BitmapInfo(size=40, width=width, height=-height, planes=1, bit_count=32)
    bits = c.c_void_p()
    dc = make_dc(None)
    bitmap = make_dib(dc, c.byref(info), 0, c.byref(bits), None, 0)
    assert dc and bitmap and bits, 'Window capture buffer allocation failed'
    previous = select_object(dc, bitmap)
    try:
        def rendered_frame():
            if not capture_window(hwnd, dc, 2):
                return None
            frame = Image.frombytes('RGB', (width, height), c.string_at(bits, width * height * 4), 'raw', 'BGRX')
            colors = frame.getcolors(10000)
            return frame if colors is None or len(colors) > 20 else None

        frame = until(rendered_frame, f'{name} did not contain a rendered window', timeout=2)
        if style(hwnd, -20) & 0x00400000:  # PrintWindow's bitmap is mirrored for WS_EX_LAYOUTRTL.
            frame = frame.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        frame.save(out / name)
    finally:
        select_object(dc, previous)
        delete_object(bitmap)
        destroy_dc(dc)
    return [width, height]


def close_process(process, hwnd):
    if process.poll() is None and hwnd:
        m.post(hwnd, 0x0010, 0, 0)
    try:
        process.wait(timeout=6)
    except subprocess.TimeoutExpired:
        process.terminate()
        process.wait(timeout=4)
        raise


def check_main():
    process = subprocess.Popen([str(m.PROGRAMS['Win32']), '--demo'], env={**os.environ, 'HONOR_UI_LANGUAGE': 'zh-Hans'})
    app = None
    try:
        app = until(lambda: top(process.pid, 'HonorUiWin32'), 'main window')
        until(lambda: control(app, title='40–70%', cls='Button'), 'battery options')
        bring_forward(app)
        report = {'grouped_image': capture(app, 'native-settings.png')}
        click(app, '40–70%')
        click(app, '快捷面板')
        assert control(app, title='预览并应用') and enabled(control(app, title='预览并应用'))
        report['shared_draft_between_grouped_and_quick'] = True
        report['quick_image'] = capture(app, 'native-quick.png')
        click(app, '方案工作台')
        click(app, '电池续航')
        report['profile_image'] = capture(app, 'native-profiles.png')
        click(app, '预览并应用')
        dialog = until(lambda: top(process.pid, 'HonorUiDialog'), 'review window')
        report['review_image'] = capture(dialog, 'native-review.png')
        click(dialog, '试改并恢复')
        until(lambda: not window_valid(dialog), 'try and restore did not close review')
        assert enabled(control(app, title='预览并应用')), 'try and restore lost draft'
        click(app, '预览并应用')
        dialog = until(lambda: top(process.pid, 'HonorUiDialog'), 'second review')
        click(dialog, '模拟回读不一致并恢复原值')
        click(dialog, '应用并回读')
        until(lambda: not window_valid(dialog), 'failure did not close review')
        assert enabled(control(app, title='预览并应用')), 'failure lost draft'
        click(app, '预览并应用')
        dialog = until(lambda: top(process.pid, 'HonorUiDialog'), 'third review')
        click(dialog, '应用并回读')
        until(lambda: not window_valid(dialog), 'apply did not finish')
        click(app, '撤销上次')
        assert not enabled(control(app, title='预览并应用')), 'Undo left draft'
        report['try_failure_apply_undo'] = True

        click(app, '分组设置')
        click(app, '性能与散热')
        click(app, '查看能效倾向 EPP的说明')
        help_window = until(lambda: top(process.pid, 'HonorUiDialog'), 'setting help')
        report['help_image'] = capture(help_window, 'native-help.png')
        click(help_window, '关闭说明')
        click(app, '高级 CPU 设置')
        pane = control(app, cls='HonorUiPane')
        assert pane
        _, extent, page = scroll_state(pane)
        assert extent > page
        send(pane, 0x0115, 7, 0)  # WM_VSCROLL / SB_BOTTOM
        position, _, _ = scroll_state(pane)
        assert position > 0
        click(app, '显示')
        click(app, '性能与散热')
        assert scroll_state(pane)[0] == position
        report['scroll_restored'] = position
        send(pane, 0x0115, 6, 0)
        number = control(pane, cls='Edit')
        assert number and named(number) == '25'
        edit(number, '101')
        click(app, '预览并应用')
        assert not top(process.pid, 'HonorUiDialog'), 'out-of-range value was accepted'
        edit(number, '36')
        click(app, '电池')
        assert named(control(pane, cls='Edit')) == '50'
        edit(control(pane, cls='Edit'), '56')
        click(app, '插电')
        assert named(control(pane, cls='Edit')) == '36', 'AC draft lost on power selection'
        click(app, '放弃更改')
        assert named(control(pane, cls='Edit')) == '25'
        report['numeric_check_and_ac_dc'] = True
        report['performance_image'] = capture(app, 'native-performance.png')

        before = foreground()
        click(app, '浮窗预览')
        toast = until(lambda: top(process.pid, 'HonorNativeToast'), 'preview toast')
        assert m.visible(toast)
        assert foreground() == before and toast != before
        assert style(toast, -20) & 0x08000000  # WS_EX_NOACTIVATE
        until(lambda: opacity(toast) == 255, 'preview toast did not finish entering')
        report['toast_image'] = capture(toast, 'native-toast.png')
        click(app, '浮窗预览')
        assert top(process.pid, 'HonorNativeToast') == toast
        until(lambda: not m.visible(toast), 'toast hide timer did not fire')
        report['toast_reused_no_activation_and_auto_hide'] = True
        return report
    finally:
        close_process(process, app)


def check_listener():
    executable = out / 'Replacement' / 'HonorReplacementProbe.exe'
    with tempfile.TemporaryDirectory(prefix='HonorNativeToast-') as directory:
        log = Path(directory) / 'listener.log'
        process = subprocess.Popen([str(executable), str(log)])
        listener = None
        try:
            listener = until(lambda: top(process.pid, 'HonorReplacementProbe'), 'listener window')
            until(lambda: log.is_file() and ' ready ' in log.read_text(), 'WMI listener ready')
            before = m.metrics({process.pid})[process.pid]
            start = time.perf_counter()
            assert m.post(listener, 0x8001, 647, 0)
            popup = until(lambda: top(process.pid, 'HonorNativeToast'), 'listener toast')
            until(lambda: m.visible(popup) and opacity(popup) > 0, 'listener popup visible')
            shown_ms = (time.perf_counter() - start) * 1000
            after = m.metrics({process.pid})[process.pid]
            until(lambda: not m.visible(popup), 'listener popup auto-hide')
            return {'private_mib_before_toast': before[0] / m.MB,
                    'private_mib_after_toast': after[0] / m.MB,
                    'visible_ms_upper_bound': round(shown_ms, 3)}
        finally:
            close_process(process, listener)


if __name__ == '__main__':
    set_awareness(c.c_void_p(-4))
    results = check_main()
    results['listener'] = check_listener()
    (root / 'native-ui-checks.json').write_text(json.dumps(results, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    print(json.dumps(results, ensure_ascii=False, indent=2), flush=True)
