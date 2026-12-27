
import json
import threading
import tkinter as tk
from datetime import datetime
from tkinter import scrolledtext
from urllib import error, request

SERVIDOR_BASE = "http://TU_IP"
INTERVALO_MS = 1000
UMBRAL = 1.50

# Paleta alineada con Web y Android
BG = "#0b1120"
CARD = "#1e293b"
BORDER = "#334155"
TEXT = "#f8fafc"
MUTED = "#94a3b8"
GREEN_BG, GREEN_FG = "#065f46", "#6ee7b7"
RED_BG, RED_FG = "#991b1b", "#fca5a5"
WAIT_BG, WAIT_FG = "#334155", "#cbd5e1"
RAK_COLOR = "#38bdf8"
AND_COLOR = "#fb923c"
UMBRAL_COLOR = "#ef4444"


class MonitorEscritorioApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("Monitor IoT de Vibraciones — Escritorio (AWS + MongoDB + IA)")
        self.root.geometry("920x720")
        self.root.configure(bg=BG)
        self.root.minsize(780, 620)

        self._actualizando = False
        self._consultando_ia = False

        self._construir_ui()
        self._programar_ciclo()

    def _construir_ui(self):
        # Cabecera
        header = tk.Frame(self.root, bg=BG)
        header.pack(fill="x", padx=20, pady=(16, 10))

        titulo_box = tk.Frame(header, bg=BG)
        titulo_box.pack(side="left")
        tk.Label(
            titulo_box,
            text="Monitor de Vibraciones en Tiempo Real (Escritorio)",
            bg=BG,
            fg=TEXT,
            font=("Sans", 15, "bold"),
        ).pack(anchor="w")
        tk.Label(
            titulo_box,
            text=f"Fuente: {SERVIDOR_BASE}  •  Actualización cada {INTERVALO_MS} ms",
            bg=BG,
            fg=MUTED,
            font=("Sans", 9),
        ).pack(anchor="w")

        self.lbl_sync = tk.Label(
            header,
            text="Conectando...",
            bg=WAIT_BG,
            fg=WAIT_FG,
            font=("Sans", 9, "bold"),
            padx=12,
            pady=5,
        )
        self.lbl_sync.pack(side="right")

        # Banner de alerta correlacionada
        self.lbl_alerta = tk.Label(
            self.root,
            text="",
            bg="#450a0a",
            fg="#fecaca",
            font=("Sans", 10, "bold"),
            padx=14,
            pady=8,
            anchor="w",
        )

        # Tarjetas de sensores
        cards_frame = tk.Frame(self.root, bg=BG)
        cards_frame.pack(fill="x", padx=20, pady=8)
        cards_frame.columnconfigure(0, weight=1)
        cards_frame.columnconfigure(1, weight=1)

        self.rak_widgets = self._crear_tarjeta(cards_frame, 0, "Nodo Fijo: RAK11200 + 9-Axis", RAK_COLOR)
        self.and_widgets = self._crear_tarjeta(cards_frame, 1, "Nodo Móvil: Teléfono Android", AND_COLOR)

        # Gráfico en vivo (tk.Canvas sin dependencias externas)
        chart_card = tk.Frame(self.root, bg=CARD, highlightbackground=BORDER, highlightthickness=1)
        chart_card.pack(fill="both", expand=True, padx=20, pady=8)

        chart_head = tk.Frame(chart_card, bg=CARD)
        chart_head.pack(fill="x", padx=14, pady=(10, 4))
        tk.Label(
            chart_head,
            text="Curva de Vibración Neta (m/s²)",
            bg=CARD,
            fg=TEXT,
            font=("Sans", 11, "bold"),
        ).pack(side="left")
        tk.Label(
            chart_head,
            text="● RAK11200   ● Android   -- Umbral 1.50",
            bg=CARD,
            fg=MUTED,
            font=("Sans", 9),
        ).pack(side="right")

        self.canvas = tk.Canvas(chart_card, bg="#0f172a", height=190, highlightthickness=0)
        self.canvas.pack(fill="both", expand=True, padx=14, pady=(2, 12))

        # Panel Asistente IA (Groq / DeepSeek)
        ia_card = tk.Frame(self.root, bg=CARD, highlightbackground=BORDER, highlightthickness=1)
        ia_card.pack(fill="x", padx=20, pady=(8, 18))

        tk.Label(
            ia_card,
            text="Asistente IA de Diagnóstico (MongoDB → Groq / DeepSeek)",
            bg=CARD,
            fg=TEXT,
            font=("Sans", 11, "bold"),
        ).pack(anchor="w", padx=14, pady=(10, 6))

        ia_controls = tk.Frame(ia_card, bg=CARD)
        ia_controls.pack(fill="x", padx=14, pady=(0, 8))

        self.entry_pregunta = tk.Entry(
            ia_controls,
            bg="#0f172a",
            fg=TEXT,
            insertbackground=TEXT,
            relief="flat",
            font=("Sans", 10),
        )
        self.entry_pregunta.insert(0, "Analiza el estado actual de ambos sensores y posibles anomalías.")
        self.entry_pregunta.pack(side="left", fill="x", expand=True, ipady=6, padx=(0, 10))

        self.btn_ia = tk.Button(
            ia_controls,
            text="Diagnosticar con IA",
            bg="#10b981",
            fg="#0b1120",
            activebackground="#34d399",
            font=("Sans", 10, "bold"),
            relief="flat",
            padx=16,
            pady=6,
            command=self._disparar_ia,
        )
        self.btn_ia.pack(side="right")

        self.txt_ia = scrolledtext.ScrolledText(
            ia_card,
            height=6,
            bg="#0f172a",
            fg="#e2e8f0",
            font=("Sans", 10),
            wrap="word",
            relief="flat",
            state="disabled",
        )
        self.txt_ia.pack(fill="x", padx=14, pady=(0, 12))
        self._escribir_ia("Presiona 'Diagnosticar con IA' para analizar los últimos 30 registros de MongoDB.")

    def _crear_tarjeta(self, parent, col, titulo, accent):
        frame = tk.Frame(parent, bg=CARD, highlightbackground=BORDER, highlightthickness=1)
        pad = (0, 8) if col == 0 else (8, 0)
        frame.grid(row=0, column=col, sticky="ew", padx=pad)

        tk.Label(frame, text=titulo, bg=CARD, fg=accent, font=("Sans", 10, "bold")).pack(
            anchor="w", padx=16, pady=(12, 6)
        )
        lbl_estado = tk.Label(
            frame, text="Esperando...", bg=WAIT_BG, fg=WAIT_FG, font=("Sans", 9, "bold"), padx=10, pady=3
        )
        lbl_estado.pack(anchor="w", padx=16)

        lbl_vib = tk.Label(frame, text="-- m/s²", bg=CARD, fg=TEXT, font=("Sans", 22, "bold"))
        lbl_vib.pack(anchor="w", padx=16, pady=(8, 2))

        lbl_ejes = tk.Label(
            frame, text="ax: -- | ay: -- | az: --", bg=CARD, fg=MUTED, font=("Monospace", 9)
        )
        lbl_ejes.pack(anchor="w", padx=16, pady=(0, 12))

        return {"estado": lbl_estado, "vib": lbl_vib, "ejes": lbl_ejes}

    def _http_json(self, path, method="GET", body=None, timeout=5):
        url = f"{SERVIDOR_BASE}{path}"
        data = json.dumps(body).encode("utf-8") if body is not None else None
        headers = {"Content-Type": "application/json"} if body is not None else {}
        req = request.Request(url, data=data, headers=headers, method=method)
        with request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def _programar_ciclo(self):
        if not self._actualizando:
            self._actualizando = True
            threading.Thread(target=self._descargar_datos, daemon=True).start()
        self.root.after(INTERVALO_MS, self._programar_ciclo)

    def _descargar_datos(self):
        try:
            estado = self._http_json("/api/estado", timeout=4)
            recientes = self._http_json("/api/telemetria/recientes", timeout=4)
            self.root.after(0, self._actualizar_ui, estado, recientes, None)
        except Exception as exc:
            self.root.after(0, self._actualizar_ui, None, None, str(exc))
        finally:
            self._actualizando = False

    def _actualizar_tarjeta(self, widgets, datos):
        if not datos:
            return
        est = datos.get("estado", "Estable")
        if est == "En Movimiento":
            widgets["estado"].config(text=est, bg=RED_BG, fg=RED_FG)
        else:
            widgets["estado"].config(text=est, bg=GREEN_BG, fg=GREEN_FG)

        vib = float(datos.get("vibracion_neta", 0.0))
        widgets["vib"].config(text=f"{vib:.2f} m/s²")
        ejes = datos.get("ejes", {})
        widgets["ejes"].config(
            text=f"ax: {ejes.get('ax', '--')} | ay: {ejes.get('ay', '--')} | az: {ejes.get('az', '--')}"
        )

    def _actualizar_ui(self, estado, recientes, err):
        if err:
            self.lbl_sync.config(text=f"Sin conexión ({err[:24]})", bg=RED_BG, fg=RED_FG)
            return

        hora = datetime.now().strftime("%H:%M:%S")
        self.lbl_sync.config(text=f"En vivo • {hora}", bg="#0f291e", fg=GREEN_FG)

        self._actualizar_tarjeta(self.rak_widgets, estado.get("rak11200_fijo"))
        self._actualizar_tarjeta(self.and_widgets, estado.get("android_movil"))

        alerta = estado.get("ultima_alerta_correlacionada")
        if alerta:
            h_alerta = datetime.fromtimestamp(alerta.get("timestamp", 0)).strftime("%H:%M:%S")
            nodos = " y ".join(alerta.get("nodos_involucrados", []))
            vib_a = float(alerta.get("vibracion_disparadora", 0.0))
            self.lbl_alerta.config(
                text=f"ALERTA MULTI-NODO ({h_alerta}): movimiento simultáneo en {nodos} — Pico: {vib_a:.2f} m/s²"
            )
            if not self.lbl_alerta.winfo_ismapped():
                self.lbl_alerta.pack(fill="x", padx=20, pady=(0, 6), before=self.root.winfo_children()[2])

        self._dibujar_grafico(recientes or [])

    def _dibujar_grafico(self, registros):
        c = self.canvas
        c.delete("all")
        w = max(c.winfo_width(), 400)
        h = max(c.winfo_height(), 160)
        pad_l, pad_r, pad_t, pad_b = 42, 16, 14, 24
        plot_w = w - pad_l - pad_r
        plot_h = h - pad_t - pad_b

        solo_rak = [d for d in registros if d.get("nodo_id") == "rak11200_fijo"][::-1]
        solo_and = [d for d in registros if d.get("nodo_id") == "android_movil"][::-1]

        todos_valores = [float(d.get("vibracion_neta", 0.0)) for d in (solo_rak + solo_and)]
        max_y = max([3.0, UMBRAL + 0.5] + todos_valores) * 1.1

        def y_pos(val):
            return pad_t + plot_h - (val / max_y) * plot_h

        # Líneas guía horizontales
        for paso in range(5):
            val = (max_y / 4) * paso
            y = y_pos(val)
            c.create_line(pad_l, y, w - pad_r, y, fill="#1e293b")
            c.create_text(pad_l - 6, y, text=f"{val:.1f}", fill=MUTED, anchor="e", font=("Sans", 8))

        # Línea punteada de umbral (1.50 m/s²)
        y_umb = y_pos(UMBRAL)
        c.create_line(pad_l, y_umb, w - pad_r, y_umb, fill=UMBRAL_COLOR, dash=(5, 4), width=1.5)

        def trazar_serie(serie, color):
            if len(serie) < 2:
                return
            pts = []
            for idx, item in enumerate(serie):
                x = pad_l + (idx / (len(serie) - 1)) * plot_w
                y = y_pos(float(item.get("vibracion_neta", 0.0)))
                pts.extend([x, y])
                c.create_oval(x - 2.5, y - 2.5, x + 2.5, y + 2.5, fill=color, outline="")
            c.create_line(*pts, fill=color, width=2, smooth=False)

        trazar_serie(solo_rak, RAK_COLOR)
        trazar_serie(solo_and, AND_COLOR)

        if solo_rak:
            t_ini = datetime.fromtimestamp(solo_rak[0]["timestamp_recepcion"]).strftime("%H:%M:%S")
            t_fin = datetime.fromtimestamp(solo_rak[-1]["timestamp_recepcion"]).strftime("%H:%M:%S")
            c.create_text(pad_l, h - 8, text=t_ini, fill=MUTED, anchor="w", font=("Sans", 8))
            c.create_text(w - pad_r, h - 8, text=t_fin, fill=MUTED, anchor="e", font=("Sans", 8))

    def _escribir_ia(self, texto):
        self.txt_ia.config(state="normal")
        self.txt_ia.delete("1.0", tk.END)
        self.txt_ia.insert(tk.END, texto)
        self.txt_ia.config(state="disabled")

    def _disparar_ia(self):
        if self._consultando_ia:
            return
        pregunta = self.entry_pregunta.get().strip()
        self._consultando_ia = True
        self.btn_ia.config(state="disabled", text="Consultando...")
        self._escribir_ia("Analizando lecturas recientes en MongoDB con el asistente IA...")
        threading.Thread(target=self._consultar_ia_worker, args=(pregunta,), daemon=True).start()

    def _consultar_ia_worker(self, pregunta):
        try:
            res = self._http_json(
                "/api/ia/diagnosticar",
                method="POST",
                body={"pregunta": pregunta},
                timeout=25,
            )
            encabezado = f"[{res.get('proveedor', '').upper()} • {res.get('modelo', '')}]\n"
            salida = encabezado + res.get("diagnostico", "Sin respuesta.")
        except error.HTTPError as e:
            detalle = e.read().decode("utf-8", errors="ignore")
            salida = f"Error HTTP {e.code}: {detalle}"
        except Exception as exc:
            salida = f"Error al consultar IA: {exc}"
        self.root.after(0, self._finalizar_ia, salida)

    def _finalizar_ia(self, texto):
        self._escribir_ia(texto)
        self.btn_ia.config(state="normal", text="Diagnosticar con IA")
        self._consultando_ia = False


if __name__ == "__main__":
    ventana = tk.Tk()
    MonitorEscritorioApp(ventana)
    ventana.mainloop()
