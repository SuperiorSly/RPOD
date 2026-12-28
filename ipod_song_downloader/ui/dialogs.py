"""Simple dark-theme dialogs (all modal, main-thread only)."""
from __future__ import annotations

import customtkinter as ctk

LEGAL_TEXT = (
    "Only download music you have the right to use, such as your own purchases, "
    "free or royalty-free music, and content that allows downloads. "
    "You are responsible for what you download."
)

FORMAT_TEXT = (
    "Your SD card is not FAT32.\n\n"
    "The DIY iPod can only read FAT32 cards. To format it yourself:\n"
    "1. Copy any files you want to keep off the card (formatting erases everything, including /ipod).\n"
    "2. Open File Explorer, right-click the SD card drive and choose Format.\n"
    "3. Set File system to FAT32 (for cards over 32 GB, Windows may only offer exFAT — "
    "use a 32 GB or smaller card, or a FAT32 formatting tool you trust).\n"
    "4. Leave 'Quick Format' checked and click Start.\n"
    "5. Put the card back in the reader and click Refresh in this app.\n\n"
    "This program never formats your card automatically."
)


class Modal(ctk.CTkToplevel):
    def __init__(self, parent, title: str, width: int = 480, height: int = 260):
        super().__init__(parent)
        self.title(title)
        self.geometry(f"{width}x{height}")
        self.resizable(False, False)
        self.transient(parent)
        self.after(50, self._center_and_grab)
        self.result = None

    def _center_and_grab(self):
        try:
            self.update_idletasks()
            x = self.master.winfo_rootx() + (self.master.winfo_width() - self.winfo_width()) // 2
            y = self.master.winfo_rooty() + (self.master.winfo_height() - self.winfo_height()) // 2
            self.geometry(f"+{max(0, x)}+{max(0, y)}")
            self.grab_set()
            self.focus_force()
        except Exception:
            pass

    def close(self):
        try:
            self.grab_release()
        except Exception:
            pass
        self.destroy()


def show_message(parent, title: str, text: str, width: int = 480, height: int = 240) -> None:
    d = Modal(parent, title, width, height)
    ctk.CTkLabel(d, text=text, justify="left", wraplength=width - 40).pack(padx=20, pady=(20, 10), anchor="w")
    ctk.CTkButton(d, text="OK", width=100, command=d.close).pack(pady=(0, 20))
    parent.wait_window(d)


def ask_legal(parent) -> bool:
    d = Modal(parent, "Before you start", 520, 230)
    ctk.CTkLabel(d, text="Important notice", font=ctk.CTkFont(size=18, weight="bold")).pack(padx=20, pady=(20, 8), anchor="w")
    ctk.CTkLabel(d, text=LEGAL_TEXT, justify="left", wraplength=480).pack(padx=20, anchor="w")
    def accept():
        d.result = True
        d.close()
    ctk.CTkButton(d, text="I understand", width=140, command=accept).pack(pady=20)
    parent.wait_window(d)
    return bool(d.result)


def ask_yes_no(parent, title: str, text: str) -> bool:
    d = Modal(parent, title, 460, 200)
    ctk.CTkLabel(d, text=text, justify="left", wraplength=420).pack(padx=20, pady=(24, 10), anchor="w")
    row = ctk.CTkFrame(d, fg_color="transparent")
    row.pack(pady=10)
    def yes():
        d.result = True
        d.close()
    def no():
        d.result = False
        d.close()
    ctk.CTkButton(row, text="Yes", width=90, command=yes).pack(side="left", padx=8)
    ctk.CTkButton(row, text="No", width=90, command=no, fg_color="#2a3b5c").pack(side="left", padx=8)
    parent.wait_window(d)
    return bool(d.result)


def ask_text(parent, title: str, prompt: str, initial: str = "") -> str | None:
    d = Modal(parent, title, 480, 180)
    ctk.CTkLabel(d, text=prompt, justify="left", wraplength=440).pack(padx=20, pady=(18, 8), anchor="w")
    var = ctk.StringVar(value=initial)
    entry = ctk.CTkEntry(d, textvariable=var, width=440)
    entry.pack(padx=20)
    entry.focus()
    def ok():
        d.result = var.get().strip()
        d.close()
    ctk.CTkButton(d, text="OK", width=100, command=ok).pack(pady=16)
    d.bind("<Return>", lambda _e: ok())
    parent.wait_window(d)
    return d.result
