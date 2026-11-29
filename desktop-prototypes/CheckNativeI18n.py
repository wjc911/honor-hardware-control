"""Run the localized native layouts at representative Windows scale factors."""

import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import re
import subprocess
import uuid
import winreg

import CheckNativeUi as ui
import Measure as m

ROOT = Path(__file__).resolve().parent
LANGUAGES = ('zh-Hans', 'en', 'es', 'hi', 'ar', 'pt', 'fr', 'ja', 'de', 'ru')
SCALES = (96, 120, 144, 168, 192)
LAYOUT = m.BENCH_MESSAGE + 2
move = m.bind(m.user, 'MoveWindow', w.BOOL, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.BOOL)
parent = m.bind(m.user, 'GetParent', w.HWND, w.HWND)
get_languages = m.bind(m.kernel, 'GetUserPreferredUILanguages', w.BOOL, w.DWORD,
                       c.POINTER(w.ULONG), w.LPWSTR, c.POINTER(w.ULONG))


def catalog():
    data = {}
    for line in (ROOT / 'UiLocaleData.inc').read_text(encoding='utf8').splitlines():
        values = re.findall(r'L("(?:[^"\\]|\\.)*")', line)
        if values:
            key, *translations = (json.loads(value) for value in values)
            assert key not in data and len(translations) == len(LANGUAGES), key
            data[key] = translations
    return data


def check_coverage(labels):
    supported = set(labels)
    for name in ('Win32.cpp', 'ReplacementProbe.cpp', 'NativeToast.h'):
        source = (ROOT / name).read_text(encoding='utf8')
        for literal in re.findall(r'\btr\(L("(?:[^"\\]|\\.)*")\)', source):
            key = json.loads(literal)
            assert key in supported, (name, key)
    source = (ROOT / 'UiModel.generated.h').read_text(encoding='utf8')
    for kind, row in re.findall(r'inline constexpr (Field|Category|Profile|Help) \w+\[\] = \{\n(.*?)\n\};', source, re.S):
        for line in row.splitlines():
            values = [json.loads(value) for value in re.findall(r'L("(?:[^"\\]|\\.)*")', line)]
            for label in values[1:2]:
                if any('\u3400' <= char <= '\u9fff' for char in label):
                    assert label in supported, label
            additional = {
                'Category': lambda: [values[3]], 'Profile': lambda: [values[2]],
                'Help': lambda: [], 'Field': lambda: [*values[4].split('|')[1::2], values[5]],
            }
            for label in additional[kind]():
                if any('\u3400' <= char <= '\u9fff' for char in label):
                    assert label in supported, label
            if kind in ('Field', 'Help'):
                key = values[0]
                if key.startswith(('ac', 'dc')) and key not in ('dcBrightness', 'dcAdaptive'):
                    key = key[2:].removesuffix('1')
                if key in ('speaker', 'headphone'):
                    key = 'effects'
                assert '#' + key in supported, key


def screen_rect(window):
    rect = w.RECT()
    assert ui.rectangle(window, c.byref(rect))
    return rect


def system_language():
    count, size = w.ULONG(), w.ULONG()
    assert get_languages(8, c.byref(count), None, c.byref(size))  # MUI_LANGUAGE_NAME
    names = c.create_unicode_buffer(size.value)
    assert get_languages(8, c.byref(count), names, c.byref(size))
    for name in names[:].lower().split('\0'):
        if name.startswith(('zh-hant', 'zh-tw', 'zh-hk', 'zh-mo')):
            continue
        primary = name.split('-')[0]
        if primary == 'zh':
            return 0
        if primary in LANGUAGES:
            return LANGUAGES.index(primary)
    return 1


def check_one(locale_index, dpi, labels, automatic=False):
    tag = LANGUAGES[locale_index]
    translate = lambda key: labels[key][locale_index]
    token = uuid.uuid4().hex
    name = 'Local\\HonorUi-' + token
    ready = m.make_event(None, False, False, name + '-ready')
    done = m.make_event(None, False, False, name + '-done')
    env = {**os.environ, 'HONOR_UI_LANGUAGE': 'system' if automatic else tag, 'HONOR_UI_TEST_DPI': str(dpi)}
    process = subprocess.Popen([str(m.PROGRAMS['Win32']), '--bench', token], env=env)
    app = None
    issues = []

    def command(message, value=0, details=0):
        assert m.post(app, message, value, details) and m.wait(done, 5000) == 0, (tag, dpi, message, value)

    def audit(view):
        command(LAYOUT)
        count = m.get_property(app, 'HonorUi.LayoutIssues') - 1
        if count:
            dialog = ui.top(process.pid, 'HonorUiDialog') or app
            texts = []

            @m.WINDOW_CALLBACK
            def marked(hwnd, _):
                if m.visible(hwnd) and m.get_property(hwnd, 'HonorUi.Clipped'):
                    texts.append(ui.named(hwnd))
                return True

            ui.children(dialog, marked, 0)
            issues.append({'view': view, 'count': count, 'text': texts})

    try:
        assert m.wait(ready, 6000) == 0
        app = m.find_window(process.pid, 'Win32')
        assert m.get_property(app, 'HonorUi.Locale') == locale_index + 1
        assert bool(ui.style(app, -20) & 0x00400000) == (tag == 'ar')  # WS_EX_LAYOUTRTL
        box = screen_rect(app)
        assert move(app, box.left, box.top, round(700*dpi/96), round(510*dpi/96), True)
        for category in range(1, 7):
            command(m.BENCH_MESSAGE, category)
            audit(f'category {category}')
        nav = ui.control(app, title=translate('性能与散热'))
        pane = ui.control(app, cls='HonorUiPane')
        assert nav and pane and (screen_rect(nav).left > screen_rect(pane).left) == (tag == 'ar')
        command(m.BENCH_MESSAGE, 201)
        audit('quick panel')
        command(m.BENCH_MESSAGE, 202)
        audit('presets')
        command(m.BENCH_MESSAGE, 203)
        command(m.BENCH_MESSAGE, 2)
        title = translate('查看') + translate('能效倾向 EPP') + translate('的说明')
        help_button = ui.control(app, title=title, cls='Button')
        assert help_button, (tag, title)
        assert m.post(parent(help_button), 0x0111, 0, help_button)
        help_window = ui.until(lambda: ui.top(process.pid, 'HonorUiDialog'), 'localized help')
        audit('help')
        if tag in ('ar', 'hi', 'de') and dpi == 192:
            ui.capture(help_window, f'native-help-{tag}-200.png')
        command(m.BENCH_MESSAGE, 212)
        command(m.BENCH_MESSAGE, 1)
        command(m.BENCH_MESSAGE, 211)
        review = ui.until(lambda: ui.top(process.pid, 'HonorUiDialog'), 'localized apply preview')
        assert ui.control(review, title=translate('应用并回读')), (tag, dpi, 'apply label')
        audit('review')
        command(m.BENCH_MESSAGE, 212)
        command(m.BENCH_MESSAGE, 101)
        command(m.BENCH_MESSAGE, 102)

        command(m.TOAST_MESSAGE, 0, 1)
        toast = m.find_window(process.pid, 'Win32', 'HonorNativeToast')
        rect = screen_rect(toast)
        assert m.visible(toast) and ui.opacity(toast) == 255 and rect.right > rect.left
        assert rect.bottom-rect.top >= round(55*dpi/96)
        if tag in ('ar', 'hi', 'de') and dpi == 192:
            command(m.BENCH_MESSAGE, 2)
            ui.capture(app, f'native-ui-{tag}-200.png')
            command(m.TOAST_MESSAGE, 0, 1)
            ui.capture(toast, f'native-toast-{tag}-200.png')
        return {'language': tag, 'dpi': dpi, 'automatic': automatic, 'issues': issues}
    finally:
        ui.close_process(process, app)
        m.close_handle(ready)
        m.close_handle(done)


def check_live_language(labels):
    register_message = m.bind(m.user, 'RegisterWindowMessageW', w.UINT, w.LPCWSTR)
    language_changed = register_message('HonorHardwareControl.UiLanguageChanged')
    assert language_changed
    env = {name: value for name, value in os.environ.items() if name != 'HONOR_UI_LANGUAGE'}
    process = app = None
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, r'Software\HonorHardwareControl') as key:
        try:
            saved = winreg.QueryValueEx(key, 'Language')
        except FileNotFoundError:
            saved = None
        try:
            winreg.SetValueEx(key, 'Language', 0, winreg.REG_SZ, 'en')
            process = subprocess.Popen([str(m.PROGRAMS['Win32']), '--demo'], env=env)
            app = ui.until(lambda: ui.top(process.pid, 'HonorUiWin32'), 'language test window')
            ui.click(app, labels['性能与散热'][1])
            for tag in ('ar', 'ja', 'system'):
                index = system_language() if tag == 'system' else LANGUAGES.index(tag)
                winreg.SetValueEx(key, 'Language', 0, winreg.REG_SZ, tag)
                assert m.post(app, language_changed, 0, 0)
                selector = ui.until(lambda: ui.control(app, title=labels['语言'][index]),
                                    f'visible language selector after switching to {tag}')
                assert selector and ui.named(app) == labels['HONOR 硬件控制'][index]
                assert bool(ui.style(app, -20) & 0x00400000) == (index == LANGUAGES.index('ar'))
                pane = ui.control(app, cls='HonorUiPane')
                fold = pane and ui.control(pane, title=labels['高级 CPU 设置'][index])
                assert fold, f'performance page missing after switching to {tag}'
        finally:
            try:
                if process:
                    ui.close_process(process, app)
            finally:
                if saved is None:
                    try:
                        winreg.DeleteValue(key, 'Language')
                    except FileNotFoundError:
                        pass
                else:
                    winreg.SetValueEx(key, 'Language', 0, saved[1], saved[0])


if __name__ == '__main__':
    ui.set_awareness(c.c_void_p(-4))
    labels = catalog()
    check_coverage(labels)
    check_live_language(labels)
    report = []
    for index, tag in enumerate(LANGUAGES):
        for dpi in SCALES:
            case = check_one(index, dpi, labels)
            report.append(case)
            print(f"{tag:7} {dpi:3} DPI {json.dumps(case['issues'])}", flush=True)
    automatic = check_one(system_language(), 168, labels, automatic=True)
    report.append(automatic)
    print(f"System preference selected {automatic['language']}: {json.dumps(automatic['issues'])}", flush=True)
    (ROOT / 'native-i18n-checks.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    assert all(not case['issues'] for case in report)
