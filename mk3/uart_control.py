"""Windows control window for MK3. Run with the Pi's USB-TTL COM port."""

import argparse
import tkinter as tk
from tkinter import ttk

import serial


class Control:
    def __init__(self, root, port):
        self.root = root
        self.port = port
        self.state = "WAIT"
        self.key_down = False
        self.incoming = bytearray()
        self.status = tk.StringVar(value="Waiting for Pi (115200 baud)…")
        ttk.Label(root, textvariable=self.status, padding=8).pack(fill="x")
        buttons = ttk.Frame(root, padding=8)
        buttons.pack(fill="x")
        self.record = ttk.Button(buttons, text="Record / stop (Space)", command=self.toggle)
        self.record.pack(side="left")
        self.wav = ttk.Button(buttons, text="USB WAV", command=lambda: self.file(b"W"))
        self.wav.pack(side="left")
        self.pcm = ttk.Button(buttons, text="USB PCM", command=lambda: self.file(b"P"))
        self.pcm.pack(side="left")
        self.output = tk.Text(root, height=16, width=82, wrap="word")
        self.output.pack(fill="both", expand=True, padx=8, pady=8)
        self.output.configure(state="disabled")
        root.bind_class("MK3Space", "<KeyPress-space>", self.space_down)
        root.bind_class("MK3Space", "<KeyRelease-space>", self.space_up)
        for widget in (root, self.record, self.wav, self.pcm, self.output):
            widget.bindtags(("MK3Space", *widget.bindtags()))
        root.bind("<FocusOut>", self.focus_out)
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.mode("WAIT")
        self.write(b"?")
        root.after(25, self.receive)

    def mode(self, state, mic=None):
        if mic is not None:
            self.mic = mic
        self.state = state
        self.record.configure(state="normal" if state == "RECORDING" or (
            state == "READY" and self.mic) else "disabled")
        for button in (self.wav, self.pcm):
            button.configure(state="normal" if state == "READY" else "disabled")

    def write(self, command):
        try:
            self.port.write(command)
        except serial.SerialException as error:
            self.status.set(str(error))
            self.mode("ERROR")

    def toggle(self):
        if self.state == "READY" and self.mic:
            self.mode("PENDING")
            self.write(b"S")
        elif self.state == "RECORDING":
            self.mode("PENDING")
            self.write(b"E")

    def file(self, command):
        if self.state == "READY":
            self.mode("PENDING")
            self.write(command)

    def space_down(self, _event):
        if not self.key_down:
            self.key_down = True
            self.toggle()
        return "break"

    def space_up(self, _event):
        self.key_down = False
        return "break"

    def focus_out(self, _event):
        self.key_down = False

    def append(self, line):
        self.output.configure(state="normal")
        self.output.insert("end", line + "\n")
        if int(self.output.index("end-1c").split(".")[0]) > 500:
            self.output.delete("1.0", "101.0")
        self.output.see("end")
        self.output.configure(state="disabled")

    def message(self, line):
        if not line.startswith("@MK3 "):
            return
        kind, _, body = line[5:].partition(" ")
        if kind == "READY":
            mic = "mic=1" in body.split()
            self.mode("READY", mic)
            self.status.set("Ready. Press Space to record." if mic else "Microphone unavailable. USB files are available.")
        elif kind == "RECORDING":
            self.mode("RECORDING")
            self.status.set("Recording (15 s max). Press Space to stop.")
        elif kind == "BUSY":
            self.mode("BUSY")
            self.status.set("Transcribing…")
        elif kind == "BOOT":
            self.mode("WAIT")
            self.status.set("Pi booting: " + body)
        elif kind == "LOADING":
            self.mode("WAIT")
            self.status.set("Loading Whisper Tiny…")
        elif kind == "FATAL":
            self.mode("ERROR")
            self.status.set("Pi stopped: " + body)
        if kind in {"BOOT", "LOADING", "READY", "CAPTURE", "TEXT", "PERF", "ERROR", "FATAL"}:
            self.append(body if kind == "TEXT" else f"{kind} {body}")

    def receive(self):
        try:
            self.incoming.extend(self.port.read(min(self.port.in_waiting, 8192)))
        except serial.SerialException as error:
            self.mode("ERROR")
            self.status.set(str(error))
            return

        data = self.incoming.split(b"\n")
        self.incoming = bytearray(data.pop())
        if len(self.incoming) > 8192:
            self.incoming.clear()
        for line in data:
            self.message(line.rstrip(b"\r").decode("utf-8", errors="replace"))
        self.root.after(25, self.receive)

    def close(self):
        self.port.close()
        self.root.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="USB-TTL serial port, e.g. COM5")
    args = parser.parse_args()
    try:
        with serial.Serial(args.port, 115200, timeout=0, write_timeout=0.5) as port:
            root = tk.Tk()
            root.title("Whisper Tiny · Raspberry Pi 5")
            Control(root, port)
            root.mainloop()
    except serial.SerialException as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
