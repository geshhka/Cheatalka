"""Desktop (Windows) mainnet client for the ESP32-C3 TON wallet.

The app never sees or stores secrets: the device signs, the user confirms by
holding OK on the device for 1.5 s. Broadcast happens only after the device
bodyhash matches the host reconstruction and only for network_id == -239.
"""

import queue
import threading
import time
import tkinter as tk
from tkinter import messagebox, ttk

import ton_broadcast as tb
import ton_http as th
import ton_protocol as tp

UI_TIMEOUT_S = 60  # mirrors the device review timeout


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("TON mainnet client (подпись на плате)")
        self.geometry("640x520")
        self.dev = None
        self.info = None
        self.net_ok = False
        self.waiting = False
        self.abandoned = False
        self.pending_seqno = None
        self.q = queue.Queue()
        self._build()
        self.after(100, self._drain)

    def _build(self):
        frm = ttk.Frame(self, padding=8)
        frm.pack(fill="x")
        ttk.Label(frm, text="COM-порт:").grid(row=0, column=0, sticky="w")
        self.port_cb = ttk.Combobox(frm, values=tp.list_ports(), width=12, state="readonly")
        self.port_cb.grid(row=0, column=1, sticky="w")
        ttk.Button(frm, text="Обновить", command=self._refresh_ports).grid(row=0, column=2)
        self.connect_btn = ttk.Button(frm, text="Подключиться", command=self._connect)
        self.connect_btn.grid(row=0, column=3)
        self.info_lbl = ttk.Label(frm, text="не подключено", foreground="#555")
        self.info_lbl.grid(row=1, column=0, columnspan=4, sticky="w")

        frm2 = ttk.Frame(self, padding=8)
        frm2.pack(fill="x")
        ttk.Label(frm2, text="Получатель (raw или friendly mainnet):").grid(row=0, column=0, sticky="w")
        self.dest_e = ttk.Entry(frm2, width=52)
        self.dest_e.grid(row=0, column=1, columnspan=2, sticky="w")
        ttk.Label(frm2, text="Сумма, TON:").grid(row=1, column=0, sticky="w")
        self.amount_e = ttk.Entry(frm2, width=16)
        self.amount_e.grid(row=1, column=1, sticky="w")
        ttk.Label(frm2, text="Комментарий:").grid(row=2, column=0, sticky="w")
        self.comment_e = ttk.Entry(frm2, width=32)
        self.comment_e.grid(row=2, column=1, sticky="w")
        ttk.Label(frm2, text="seqno:").grid(row=3, column=0, sticky="w")
        self.seqno_e = ttk.Entry(frm2, width=8)
        self.seqno_e.grid(row=3, column=1, sticky="w")
        ttk.Button(frm2, text="Запросить seqno", command=self._fetch_seqno).grid(row=3, column=2)

        frm3 = ttk.Frame(self, padding=8)
        frm3.pack(fill="x")
        self.send_btn = ttk.Button(frm3, text="Подтвердите на плате: удержите OK 1,5 с. Back — отмена",
                                   command=self._on_send, state="disabled")
        self.send_btn.grid(row=0, column=0, sticky="w")
        self.cancel_btn = ttk.Button(frm3, text="Отменить", command=self._cancel, state="disabled")
        self.cancel_btn.grid(row=0, column=1, padx=6)
        self.status_lbl = ttk.Label(frm3, text="", foreground="#063")
        self.status_lbl.grid(row=1, column=0, columnspan=2, sticky="w")
        self.link_lbl = ttk.Label(frm3, text="", foreground="#00c")
        self.link_lbl.grid(row=2, column=0, columnspan=2, sticky="w")

        self.log_box = tk.Listbox(self, height=14)
        self.log_box.pack(fill="both", expand=True, padx=8, pady=(0, 8))

    def _refresh_ports(self):
        self.port_cb["values"] = tp.list_ports()

    def log(self, msg):
        self.log_box.insert("end", "%s  %s" % (time.strftime("%H:%M:%S"), msg))
        self.log_box.see("end")

    def _drain(self):
        try:
            while True:
                kind, payload = self.q.get_nowait()
                if kind == "info":
                    self.info_lbl.config(text=payload)
                elif kind == "status":
                    self.status_lbl.config(text=payload)
                elif kind == "log":
                    self.log(payload)
                elif kind == "link":
                    self.link_lbl.config(text=payload)
                elif kind == "wait":
                    self.waiting = payload
                    self.send_btn.config(state="disabled" if payload or not self.net_ok else "normal")
                    self.cancel_btn.config(state="normal" if payload else "disabled")
                elif kind == "unlock":
                    self.pending_seqno = None
                elif kind == "setseq":
                    self.seqno_e.delete(0, "end")
                    self.seqno_e.insert(0, str(payload))
                elif kind == "reconnect":
                    self.connect_btn.config(state="normal")
                elif kind == "net_ok":
                    self.net_ok = payload
                    if not self.waiting:
                        self.send_btn.config(state="normal" if payload else "disabled")
        except queue.Empty:
            pass
        self.after(100, self._drain)

    def _connect(self):
        port = self.port_cb.get()
        if not port:
            messagebox.showerror("Порт", "Выберите COM-порт")
            return
        self.connect_btn.config(state="disabled")

        def work():
            try:
                dev = tp.Device(port)
                if not dev.ping():
                    raise tp.DeviceError("no PONG")
                info = dev.get_address()
                self.dev = dev
                self.info = info
                net = "mainnet" if info["network_id"] == -239 else "СЕТЬ!=mainnet"
                self.q.put(("info", "адрес платы %s | сеть %s (network_id=%d) | ver=%d"
                              % (info["raw"], net, info["network_id"], info["ver"])))
                self.q.put(("log", "подключено: %s" % port))
                if info["network_id"] != -239:
                    self.q.put(("log", "ВНИМАНИЕ: сеть платы не mainnet — broadcast заблокирован"))
                self.q.put(("wait", False))
                self.q.put(("net_ok", info["network_id"] == -239))
            except Exception as e:
                self.q.put(("log", "ошибка подключения: %s" % e))
            finally:
                self.q.put(("reconnect", None))
        threading.Thread(target=work, daemon=True).start()

    def _fetch_seqno(self):
        if not self.info:
            messagebox.showerror("seqno", "Сначала подключитесь")
            return

        def work():
            try:
                seq = th.fetch_seqno(self.info["raw"])
                if seq is None:
                    self.q.put(("log", "seqno из toncenter недоступен — введите вручную"))
                else:
                    self.q.put(("setseq", seq))
                    self.q.put(("log", "seqno из toncenter: %d" % seq))
            except Exception as e:
                self.q.put(("log", "seqno: %s" % e))
        threading.Thread(target=work, daemon=True).start()

    def _validate(self):
        wc, hash_hex, _ = tp.parse_addr_input(self.dest_e.get())
        nano = tp.parse_ton_to_nano(self.amount_e.get())
        comment = tp.check_comment(self.comment_e.get())
        seq_raw = self.seqno_e.get().strip() or "0"
        if not seq_raw.isdigit():
            raise ValueError("seqno должен быть целым >= 0")
        return wc, hash_hex, nano, comment.decode("utf-8"), int(seq_raw)

    def _on_send(self):
        if self.waiting:
            return
        if not self.info:
            messagebox.showerror("Нет подключения", "Сначала подключитесь")
            return
        try:
            wc, hash_hex, nano, comment, seqno = self._validate()
        except Exception as e:
            messagebox.showerror("Поля", str(e))
            return
        dest_raw = "%d:%s" % (wc, hash_hex)
        net_ok = self.info["network_id"] == -239
        summary = ("сеть: %s\nполучатель: %s\nсумма: %s nanoTON\nкомментарий: %r\nseqno: %d"
                   % ("mainnet" if net_ok else "НЕ mainnet (broadcast будет заблокирован)",
                      dest_raw, nano, comment, seqno))
        if not messagebox.askyesno("Сводка", summary + "\n\nОтправить на плату?"):
            return
        if self.pending_seqno == seqno:
            messagebox.showerror("seqno", "Тот же seqno уже в работе — дождитесь завершения")
            return
        self.pending_seqno = seqno
        threading.Thread(target=self._send_worker,
                         args=(dest_raw, nano, comment, seqno), daemon=True).start()

    def _cancel(self):
        self.abandoned = True
        self.q.put(("status", "отменено в приложении; плата завершит таймаутом через 60 с"))
        self.q.put(("log", "пользователь отменил ожидание"))

    def _send_worker(self, dest_raw, nano, comment, seqno):
        self.q.put(("wait", True))
        self.abandoned = False
        try:
            state = th.recipient_state(dest_raw)
            bounce = state == "active"
            boc_hex, cell_hash = tb.build_signing_boc(dest_raw, nano, comment, seqno,
                                                      bounce=bounce,
                                                      network_id=self.info["network_id"])
            self.q.put(("log", "запрос на плату: %s nanoTON -> %s (state=%s, bounce=%s)"
                          % (nano, dest_raw, state, bounce)))
            self.q.put(("status", "ждём подтверждения на плате; если плата просит PIN — введите его на клавиатуре платы"))
            res = self.dev.sign_tx(bytes.fromhex(boc_hex), recip_uninit=(state != "active"),
                                   timeout=UI_TIMEOUT_S + 5)
            if self.abandoned:
                self.q.put(("log", "результат платы проигнорирован (отмена в приложении)"))
                return
            kind = res[0]
            if kind == "err":
                code = res[1]
                self.q.put(("log", "плата: ERR_PARSE код %d (%s)" % (code, tp.ERR_NAMES.get(code, "?"))))
                return
            if kind == "rejected":
                self.q.put(("status", "отменено на плате (Back)"))
                self.q.put(("log", "REJECTED на плате"))
                return
            if kind == "timeout":
                self.q.put(("status", "таймаут на плате (60 с)"))
                self.q.put(("log", "TIMEOUT на плате"))
                return
            sig_hex = res[1].hex()
            bh_hex = res[2].hex()
            self.q.put(("log", "подпись получена; bodyhash платы %s…" % bh_hex[:16]))
            assembled = tb.node_json("assemble_signed.mjs", boc_hex, sig_hex)
            match = tp.verify_bodyhash(boc_hex, sig_hex, bh_hex, tb.ROOT,
                                       assembler=lambda b, s: assembled)
            if not match:
                self.q.put(("status", "bodyhash не совпал — НЕ отправлено"))
                self.q.put(("log", "bodyhash mismatch: отправка заблокирована"))
                return
            self.q.put(("status", "bodyhash совпал; отправляю в mainnet…"))
            tp.assert_network(self.info["network_id"])
            lt_before = th.prev_lt(self.info["raw"])
            tx, wrapped = tb.broadcast_and_track(assembled["boc_hex"], self.info["raw"],
                                                 self.info["pubkey"], lt_before)
            if tx is None:
                self.q.put(("status", "отправлено; транзакция не найдена за 60 с"))
                self.q.put(("log", "отправлено в mainnet; транзакция не подтверждена за время опроса"))
                return
            tx_hash = th.tx_hash_hex(tx)
            self.q.put(("status", "транзакция в mainnet"))
            self.q.put(("log", "tx hash: %s" % tx_hash))
            self.q.put(("link", th.tonviewer_tx(tx)))
        except tp.GuardRefusal as e:
            self.q.put(("status", "заблокировано: %s" % e))
            self.q.put(("log", "guard: %s" % e))
        except Exception as e:
            self.q.put(("status", "ошибка: %s" % e))
            self.q.put(("log", "ошибка: %s" % e))
        finally:
            self.q.put(("wait", False))
            self.q.put(("unlock", None))


if __name__ == "__main__":
    app = App()
    app.mainloop()