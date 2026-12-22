"""
Launcher of LOKI Studio - local GUI over the LOKI programs.

    python gui/loki_studio.pyw            (console, shows the server log)
    pythonw gui/loki_studio.pyw           (Windows, no console window)

Settings: gui/loki_studio.json. Desktop shortcut: python gui/make_shortcut.py
Only the Python standard library is required.
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)


def _stop(message: str) -> None:
    """Report a start-up problem: console if there is one, otherwise a message box."""
    if getattr(sys, "frozen", False):       # package without tkinter, Windows only
        import ctypes
        ctypes.windll.user32.MessageBoxW(None, message, "LOKI Studio", 0x10)
        sys.exit(2)
    if sys.stdout is None or sys.executable.lower().endswith("pythonw.exe"):
        try:
            import tkinter
            from tkinter import messagebox
            root = tkinter.Tk()
            root.withdraw()
            messagebox.showerror("LOKI Studio", message)
        except Exception:  # noqa: BLE001
            pass
        sys.exit(2)
    sys.exit(message)


if sys.version_info < (3, 8):
    _stop("LOKI Studio needs Python 3.8 or newer.")

try:
    from studio import settings as st
    from studio.server import serve
except ImportError as exc:
    _stop(f"LOKI Studio: cannot load the package gui/studio/ ({exc}).")

if st.PACKAGED:
    # The packaged Python adds its own folder to the DLL search of every program it
    # starts; the LOKI programs and gnuplot must load their own DLLs instead.
    import ctypes
    ctypes.windll.kernel32.SetDllDirectoryW(None)

try:
    settings = st.load()
    if st.create_workspace(settings):
        settings = st.load()
    serve(settings)
except Exception as exc:  # noqa: BLE001
    _stop(f"LOKI Studio could not start:\n\n{exc}")
