"""Editable song details panel shared by Search results and 'On the card'."""
from __future__ import annotations

import io
from pathlib import Path

import customtkinter as ctk
from PIL import Image

from core.metadata import ALBUM_LIMIT, ARTIST_LIMIT, SONG_LIMIT, format_duration, truncate


class DetailsPanel(ctk.CTkFrame):
    def __init__(self, master, on_download=None, on_save=None, on_change_cover=None,
                 on_cover_pref_change=None, **kwargs):
        super().__init__(master, width=340, **kwargs)
        self.grid_propagate(False)
        self.on_download = on_download
        self.on_save = on_save
        self.on_change_cover = on_change_cover
        self.on_cover_pref_change = on_cover_pref_change
        self._image = None
        self._mode = "search"
        self._year = ""
        self._cover_url = ""
        self._thumbnail = ""
        self._album_cover_raw: bytes | None = None
        self._thumb_raw: bytes | None = None
        self._custom_cover_raw: bytes | None = None
        self._cover_path: Path | None = None
        self._duration = 0.0
        self._build()

    def _build(self):
        self.grid_columnconfigure(0, weight=1)
        hdr = ctk.CTkLabel(self, text="Song details", font=ctk.CTkFont(size=16, weight="bold"))
        hdr.grid(row=0, column=0, sticky="w", padx=16, pady=(14, 4))

        # Cover preview
        self.cover_box = ctk.CTkFrame(self, height=150, fg_color="#121426", corner_radius=10)
        self.cover_box.grid(row=1, column=0, padx=16, pady=(2, 6), sticky="ew")
        self.cover_box.grid_propagate(False)
        self.cover_label = ctk.CTkLabel(self.cover_box, text="No cover", width=132, height=132,
                                        fg_color="#1a1c33", corner_radius=8)
        self.cover_label.pack(pady=9)
        if self.on_change_cover:
            ctk.CTkButton(self.cover_box, text="Change cover", width=110, height=24,
                          font=ctk.CTkFont(size=11), command=self.on_change_cover).place(relx=1.0, rely=1.0, x=-8, y=-6, anchor="se")

        self.album_cover_var = ctk.BooleanVar(value=True)
        self.album_cover_cb = ctk.CTkCheckBox(
            self, text="Use album cover (not video thumbnail)",
            variable=self.album_cover_var, font=ctk.CTkFont(size=11),
            command=self._on_cover_pref,
        )
        self.album_cover_cb.grid(row=2, column=0, sticky="w", padx=16, pady=(0, 2))

        self.title_var = ctk.StringVar()
        self.artist_var = ctk.StringVar()
        self.album_var = ctk.StringVar()
        self.duration_var = ctk.StringVar(value="0:00")
        self.counter_var = ctk.StringVar(value="")

        self._field("Song name (max 38)", self.title_var, 3, SONG_LIMIT)
        self._field("Artist / band (max 30)", self.artist_var, 5, ARTIST_LIMIT)
        self._field("Album (max 38)", self.album_var, 7, ALBUM_LIMIT)

        r = 9
        ctk.CTkLabel(self, text="Duration", font=ctk.CTkFont(size=12)).grid(row=r, column=0, sticky="w", padx=16, pady=(6, 0))
        ctk.CTkLabel(self, textvariable=self.duration_var, width=300, anchor="w").grid(row=r + 1, column=0, sticky="ew", padx=16, pady=(0, 4))

        self.status_var = ctk.StringVar(value="Select a result to see its details.")
        ctk.CTkLabel(self, textvariable=self.status_var, font=ctk.CTkFont(size=11),
                     text_color="#8a94b0", wraplength=300, justify="left").grid(row=11, column=0, sticky="w", padx=16, pady=(4, 2))

        self.action_btn = ctk.CTkButton(self, text="Download this song", command=self._action, height=38)
        self.action_btn.grid(row=12, column=0, sticky="ew", padx=16, pady=(0, 16))

        for var in (self.title_var, self.artist_var, self.album_var):
            var.trace_add("write", lambda *_: self._update_counters())

    def _field(self, label: str, var: ctk.StringVar, row: int, limit: int):
        ctk.CTkLabel(self, text=label, font=ctk.CTkFont(size=12)).grid(row=row, column=0, sticky="w", padx=16, pady=(6, 0))
        entry = ctk.CTkEntry(self, textvariable=var)
        entry.grid(row=row + 1, column=0, sticky="ew", padx=16, pady=(0, 0))
        # enforce hard limit without ellipsis
        def guard(*_):
            v = var.get()
            if len(v) > limit:
                var.set(v[:limit])
        var.trace_add("write", guard)

    def _update_counters(self):
        self.counter_var.set(
            f"{len(self.title_var.get())}/38  |  {len(self.artist_var.get())}/30  |  {len(self.album_var.get())}/38"
        )

    def _action(self):
        if self._mode == "card" and self.on_save:
            self.on_save()
        elif self.on_download:
            self.on_download()

    def _on_cover_pref(self):
        self._show_selected_cover()
        if self.on_cover_pref_change:
            self.on_cover_pref_change(self.album_cover_var.get())

    def _show_selected_cover(self):
        if self._custom_cover_raw:
            self.set_cover(self._custom_cover_raw)
        elif self.album_cover_var.get():
            if self._album_cover_raw:
                self.set_cover(self._album_cover_raw)
            else:
                self.clear_cover()
        elif self._thumb_raw:
            self.set_cover(self._thumb_raw)
        else:
            self.clear_cover()

    def set_mode(self, mode: str):
        self._mode = mode
        self.action_btn.configure(text="Save details to file" if mode == "card" else "Download this song")
        if mode == "card":
            self.album_cover_cb.grid_remove()
        else:
            self.album_cover_cb.grid()

    def set_details(self, details: dict, cover_bytes: bytes | None = None,
                    cover_path: Path | None = None, status: str = ""):
        self.title_var.set(truncate(str(details.get("title") or ""), SONG_LIMIT))
        self.artist_var.set(truncate(str(details.get("artist") or ""), ARTIST_LIMIT))
        self.album_var.set(truncate(str(details.get("album") or ""), ALBUM_LIMIT))
        self._year = str(details.get("year") or "")[:4]
        self._duration = float(details.get("duration") or 0)
        self.duration_var.set(format_duration(self._duration))
        self._cover_url = details.get("cover_url") or ""
        self._thumbnail = details.get("thumbnail") or ""
        self._album_cover_raw = None
        self._thumb_raw = None
        self._custom_cover_raw = cover_bytes
        self._cover_path = cover_path
        if "album_cover" in details:
            self.album_cover_var.set(bool(details["album_cover"]))
        self.status_var.set(status)
        self._show_selected_cover()

    def set_album_cover(self, raw: bytes, url: str = ""):
        """Album cover found by the lookup. Shown when 'Use album cover' is on."""
        if url:
            self._cover_url = url
        self._album_cover_raw = raw
        if self.album_cover_var.get() and not self._custom_cover_raw:
            self.set_cover(raw)

    def set_thumbnail(self, raw: bytes, url: str = ""):
        """Video thumbnail. Shown when 'Use album cover' is off and no album art exists."""
        if url:
            self._thumbnail = url
        self._thumb_raw = raw
        if (not self.album_cover_var.get() or not self._album_cover_raw) and not self._custom_cover_raw:
            self.set_cover(raw)

    def set_custom_cover(self, raw: bytes):
        """User-chosen cover image; takes priority over both album art and thumbnail."""
        self._custom_cover_raw = raw
        self.set_cover(raw)

    def get_details(self) -> dict:
        use_album = self.album_cover_var.get()
        chosen = self._cover_url if (use_album and self._cover_url) else self._thumbnail
        return {
            "title": truncate(self.title_var.get(), SONG_LIMIT),
            "artist": truncate(self.artist_var.get(), ARTIST_LIMIT),
            "album": truncate(self.album_var.get(), ALBUM_LIMIT),
            "year": self._year,
            "duration": self._duration,
            "cover_url": chosen,
            "thumbnail": self._thumbnail,
            "cover_bytes": self._custom_cover_raw,
            "cover_path": self._cover_path,
            "auto_album_cover": use_album,
            "album_art": bool(use_album and self._album_cover_raw),
        }

    def set_status(self, text: str):
        self.status_var.set(text)

    def set_busy(self, busy: bool):
        self.action_btn.configure(state="disabled" if busy else "normal",
                                  text="Working..." if busy else ("Save details to file" if self._mode == "card" else "Download this song"))

    def clear_cover(self):
        self._image = None
        try:
            if self.cover_label.winfo_exists():
                self.cover_label.configure(image=None, text="No cover")
        except Exception:
            pass

    def set_cover(self, source: bytes | str | Path):
        try:
            if isinstance(source, (str, Path)):
                img = Image.open(source)
            else:
                img = Image.open(io.BytesIO(source))
            with img:
                img = img.convert("RGB")
                w, h = img.size
                side = min(w, h)
                img = img.crop(((w - side) // 2, (h - side) // 2, (w + side) // 2, (h + side) // 2))
                img = img.resize((132, 132), Image.Resampling.LANCZOS)
                self._image = ctk.CTkImage(light_image=img, dark_image=img, size=(132, 132))
            self.cover_label.configure(image=self._image, text="")
        except Exception:
            self.clear_cover()
