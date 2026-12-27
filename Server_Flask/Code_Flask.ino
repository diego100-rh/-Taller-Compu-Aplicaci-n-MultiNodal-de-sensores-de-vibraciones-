from datetime import datetime, timezone
from flask import Flask, jsonify, request
from pymongo import MongoClient
import os
import requests

app = Flask(__name__)

# =========================================================================
# 1. CONEXIÓN A MONGODB (Corre como servicio en la misma instancia AWS EC2)
# =========================================================================
cliente_mongo = MongoClient("mongodb://localhost:27017/")
db = cliente_mongo["taller_vibraciones"]
coleccion_lecturas = db["lecturas"]
coleccion_alertas = db["eventos_criticos"]


# =========================================================================
# 2. ENDPOINTS HTTP REST (INGESTA, ESTADO EN VIVO E HISTORIAL)
# =========================================================================
@app.route("/api/salud", methods=["GET"])
def verificar_salud():
    """Verifica que Flask y MongoDB estén operativos en AWS."""
    try:
        cliente_mongo.admin.command("ping")
        estado_bd = "conectado"
    except Exception as e:
        estado_bd = f"error: {str(e)}"

    return jsonify({
        "estado": "activo",
        "servidor": "aws_ec2_flask",
        "mongodb": estado_bd,
        "timestamp_utc": int(datetime.now(timezone.utc).timestamp())
    }), 200


@app.route("/api/telemetria", methods=["POST"])
def recibir_telemetria():
    """Recibe lecturas del RAK11200 o Android, las guarda en MongoDB y evalúa correlación."""
    datos = request.get_json(silent=True)
    if not datos or not datos.get("nodo_id"):
        return jsonify({"error": "JSON inválido o falta 'nodo_id'"}), 400

    ahora_unix = int(datetime.now(timezone.utc).timestamp())
    nodo_id = datos["nodo_id"]
    estado = datos.get("estado", "Estable")
    vibracion_neta = float(datos.get("vibracion_neta", 0.0))

    documento = {
        "nodo_id": nodo_id,
        "sensor": datos.get("sensor", "DESCONOCIDO"),
        "timestamp_origen": int(datos.get("timestamp_unix", ahora_unix)),
        "timestamp_recepcion": ahora_unix,
        "ejes": datos.get("ejes", {}),
        "vibracion_neta": vibracion_neta,
        "estado": estado
    }

    resultado = coleccion_lecturas.insert_one(documento)

    # Correlación multi-nodo: si este nodo se mueve, revisa si otro nodo se movió en <= 2 s
    alerta_correlacionada = False
    if estado == "En Movimiento":
        otro_movimiento = coleccion_lecturas.find_one({
            "nodo_id": {"$ne": nodo_id},
            "estado": "En Movimiento",
            "timestamp_recepcion": {"$gte": ahora_unix - 2}
        })
        if otro_movimiento:
            alerta_correlacionada = True
            coleccion_alertas.insert_one({
                "tipo": "ALERTA_CORRELACIONADA_MULTINODO",
                "timestamp": ahora_unix,
                "nodos_involucrados": [nodo_id, otro_movimiento["nodo_id"]],
                "vibracion_disparadora": vibracion_neta
            })

    return jsonify({
        "mensaje": "Guardado en MongoDB",
        "id": str(resultado.inserted_id),
        "nodo_id": nodo_id,
        "alerta_correlacionada": alerta_correlacionada
    }), 201


@app.route("/api/telemetria/recientes", methods=["GET"])
def obtener_recientes():
    """Devuelve las últimas 20 lecturas almacenadas en MongoDB."""
    cursor = coleccion_lecturas.find().sort("timestamp_recepcion", -1).limit(20)
    registros = []
    for doc in cursor:
        doc["_id"] = str(doc["_id"])
        registros.append(doc)
    return jsonify(registros), 200


# =========================================================================
# SECCIÓN DE PRUEBA (comentada hasta definir validación y respuesta JSON)
# =========================================================================
# @app.route("/api/pruebas01", methods=["POST"])
# def obtener_msj():
#     """Lógica para recepcionar información de algún usuario."""
#     datos = request.get_json(silent=True) or {}
#     return jsonify({"ok": True, "recibido": datos}), 201
# =========================================================================


@app.route("/api/estado", methods=["GET"])
def obtener_estado_vivo():
    """Entrega la última lectura de cada nodo para las interfaces en vivo."""
    ultimo_rak = coleccion_lecturas.find_one({"nodo_id": "rak11200_fijo"}, sort=[("timestamp_recepcion", -1)])
    ultimo_android = coleccion_lecturas.find_one({"nodo_id": "android_movil"}, sort=[("timestamp_recepcion", -1)])
    ultima_alerta = coleccion_alertas.find_one(sort=[("timestamp", -1)])

    for doc in (ultimo_rak, ultimo_android, ultima_alerta):
        if doc and "_id" in doc:
            doc["_id"] = str(doc["_id"])

    return jsonify({
        "rak11200_fijo": ultimo_rak,
        "android_movil": ultimo_android,
        "ultima_alerta_correlacionada": ultima_alerta
    }), 200


@app.route("/", methods=["GET"])
def panel_web():
    """Interfaz Web completa para monitorear la reacción en vivo de la máquina."""
    return """<!DOCTYPE html>
<html lang="es">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Monitor IoT de Vibraciones en Vivo</title>
  <script src="https://cdn.jsdelivr.net/npm/chart.js"></script>
  <style>
    * { box-sizing: border-box; }
    body { font-family: system-ui, -apple-system, sans-serif; background: #0b1120; color: #f8fafc; margin: 0; padding: 20px; }
    .container { max-width: 1150px; margin: 0 auto; }
    header { display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center; gap: 12px; margin-bottom: 20px; border-bottom: 1px solid #1e293b; padding-bottom: 14px; }
    h1 { font-size: 1.45rem; margin: 0; }
    .sub { color: #94a3b8; font-size: 0.88rem; margin-top: 4px; }
    .pill-live { background: #0f291e; border: 1px solid #10b981; color: #6ee7b7; padding: 6px 12px; border-radius: 999px; font-size: 0.82rem; font-weight: 600; }
    .alerta { background: #450a0a; border: 1px solid #ef4444; color: #fecaca; padding: 14px 16px; border-radius: 10px; margin-bottom: 18px; display: none; font-weight: 500; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(260px, 1fr)); gap: 16px; margin-bottom: 20px; }
    .card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 18px; }
    .card-title { color: #cbd5e1; font-size: 0.92rem; font-weight: 600; }
    .badge { display: inline-block; padding: 5px 12px; border-radius: 999px; font-weight: 700; font-size: 0.85rem; margin-top: 10px; }
    .estable { background: #065f46; color: #6ee7b7; }
    .movimiento { background: #991b1b; color: #fca5a5; }
    .esperando { background: #334155; color: #cbd5e1; }
    .valor { font-size: 2rem; font-weight: 700; margin: 10px 0 6px; letter-spacing: -0.5px; }
    .ejes { color: #94a3b8; font-family: monospace; font-size: 0.88rem; }
    .panel { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 18px; margin-bottom: 20px; }
    .panel h2 { font-size: 1.05rem; margin: 0 0 14px; color: #e2e8f0; }
    table { width: 100%; border-collapse: collapse; font-size: 0.88rem; }
    th, td { text-align: left; padding: 10px 12px; border-bottom: 1px solid #334155; }
    th { color: #94a3b8; font-weight: 600; background: #162032; }
    tr:hover { background: #263349; }
    .mono { font-family: monospace; }
  </style>
</head>
<body>
  <div class="container">
    <header>
      <div>
        <h1>Monitor de Vibraciones de Máquina en Vivo</h1>
        <div class="sub">Servidor AWS EC2 (TU_IP_AWS:5000) &bull; Persistencia en MongoDB</div>
      </div>
      <div id="sync-status" class="pill-live">Sincronizando cada 1 s</div>
    </header>

    <div id="banner-alerta" class="alerta"></div>

    <div class="grid">
      <div class="card">
        <div class="card-title">Nodo Fijo (Máquina): RAK11200 + 9-Axis</div>
        <div id="rak-estado" class="badge esperando">Cargando...</div>
        <div id="rak-vib" class="valor">-- m/s²</div>
        <div id="rak-ejes" class="ejes">ax: -- | ay: -- | az: --</div>
      </div>

      <div class="card">
        <div class="card-title">Nodo Móvil: Teléfono Android</div>
        <div id="and-estado" class="badge esperando">Esperando app móvil...</div>
        <div id="and-vib" class="valor">-- m/s²</div>
        <div id="and-ejes" class="ejes">ax: -- | ay: -- | az: --</div>
      </div>

      <div class="card">
        <div class="card-title">Pico de Reacción (Ventana Reciente)</div>
        <div id="pico-nodo" class="badge esperando">Sin datos</div>
        <div id="pico-vib" class="valor">0.00 m/s²</div>
        <div class="ejes">Umbral de alerta: 1.50 m/s²</div>
      </div>
    </div>

    <div class="panel">
      <h2>Curva de Reacción en Tiempo Real (m/s²)</h2>
      <canvas id="graficoVib" height="90"></canvas>
    </div>

    <div class="panel">
      <h2>Últimos Registros Almacenados en MongoDB</h2>
      <div style="overflow-x: auto;">
        <table>
          <thead>
            <tr>
              <th>Hora</th>
              <th>Nodo</th>
              <th>Ejes (ax, ay, az)</th>
              <th>Vibración Neta</th>
              <th>Estado</th>
            </tr>
          </thead>
          <tbody id="tabla-historial">
            <tr><td colspan="5" style="color:#94a3b8;">Cargando registros desde MongoDB...</td></tr>
          </tbody>
        </table>
      </div>
    </div>
  </div>

  <script>
    const UMBRAL = 1.50;
    const ctx = document.getElementById('graficoVib').getContext('2d');
    const grafico = new Chart(ctx, {
      type: 'line',
      data: {
        labels: [],
        datasets: [
          {
            label: 'RAK11200 (Máquina)',
            data: [],
            borderColor: '#38bdf8',
            backgroundColor: 'rgba(56, 189, 248, 0.14)',
            tension: 0.25,
            fill: true,
            pointRadius: 3
          },
          {
            label: 'Android (Móvil)',
            data: [],
            borderColor: '#fb923c',
            backgroundColor: 'rgba(251, 146, 60, 0.14)',
            tension: 0.25,
            spanGaps: true,
            pointRadius: 3
          },
          {
            label: 'Umbral (1.50 m/s²)',
            data: [],
            borderColor: '#ef4444',
            borderDash: [6, 6],
            borderWidth: 1.5,
            pointRadius: 0,
            fill: false
          }
        ]
      },
      options: {
        animation: false,
        scales: {
          y: { beginAtZero: true, grid: { color: '#334155' }, ticks: { color: '#cbd5e1' } },
          x: { grid: { color: '#334155' }, ticks: { color: '#cbd5e1' } }
        },
        plugins: { legend: { labels: { color: '#f8fafc' } } }
      }
    });

    function actualizarTarjeta(prefijo, datos) {
      const badge = document.getElementById(prefijo + '-estado');
      const vib = document.getElementById(prefijo + '-vib');
      const ejes = document.getElementById(prefijo + '-ejes');
      if (!datos) return;

      const mov = datos.estado === 'En Movimiento';
      badge.textContent = datos.estado;
      badge.className = 'badge ' + (mov ? 'movimiento' : 'estable');
      vib.textContent = Number(datos.vibracion_neta).toFixed(2) + ' m/s²';
      const e = datos.ejes || {};
      ejes.textContent = `ax: ${e.ax ?? '--'} | ay: ${e.ay ?? '--'} | az: ${e.az ?? '--'}`;
    }

    async function refrescarDatos() {
      try {
        const [resEstado, resRec] = await Promise.all([
          fetch('/api/estado'),
          fetch('/api/telemetria/recientes')
        ]);
        const estado = await resEstado.json();
        const lista = await resRec.json();

        actualizarTarjeta('rak', estado.rak11200_fijo);
        actualizarTarjeta('and', estado.android_movil);

        const banner = document.getElementById('banner-alerta');
        if (estado.ultima_alerta_correlacionada) {
          const a = estado.ultima_alerta_correlacionada;
          const hora = new Date(a.timestamp * 1000).toLocaleTimeString();
          banner.style.display = 'block';
          banner.textContent = `ALERTA MULTI-NODO (${hora}): Movimiento simultáneo en ${a.nodos_involucrados.join(' y ')} — Pico: ${Number(a.vibracion_disparadora).toFixed(2)} m/s²`;
        }

        // Calcular pico máximo en la ventana reciente
        if (lista.length > 0) {
          const picoDoc = lista.reduce((max, item) => item.vibracion_neta > max.vibracion_neta ? item : max, lista[0]);
          document.getElementById('pico-vib').textContent = Number(picoDoc.vibracion_neta).toFixed(2) + ' m/s²';
          const picoBadge = document.getElementById('pico-nodo');
          picoBadge.textContent = picoDoc.nodo_id;
          picoBadge.className = 'badge ' + (picoDoc.vibracion_neta >= UMBRAL ? 'movimiento' : 'estable');
        }

        // Actualizar gráfico con serie cronológica
        const soloRak = lista.filter(d => d.nodo_id === 'rak11200_fijo').reverse();
        const soloAnd = lista.filter(d => d.nodo_id === 'android_movil');

        grafico.data.labels = soloRak.map(d => new Date(d.timestamp_recepcion * 1000).toLocaleTimeString());
        grafico.data.datasets[0].data = soloRak.map(d => d.vibracion_neta);
        grafico.data.datasets[1].data = soloRak.map(r => {
          const cercano = soloAnd.find(a => Math.abs(a.timestamp_recepcion - r.timestamp_recepcion) <= 1);
          return cercano ? cercano.vibracion_neta : null;
        });
        grafico.data.datasets[2].data = soloRak.map(() => UMBRAL);
        grafico.update();

        // Actualizar tabla de últimos 10 registros de MongoDB
        const tbody = document.getElementById('tabla-historial');
        tbody.innerHTML = lista.slice(0, 10).map(d => {
          const hora = new Date(d.timestamp_recepcion * 1000).toLocaleTimeString();
          const e = d.ejes || {};
          const cls = d.estado === 'En Movimiento' ? 'movimiento' : 'estable';
          return `<tr>
            <td class="mono">${hora}</td>
            <td><strong>${d.nodo_id}</strong></td>
            <td class="mono">${e.ax ?? '--'}, ${e.ay ?? '--'}, ${e.az ?? '--'}</td>
            <td class="mono">${Number(d.vibracion_neta).toFixed(2)} m/s²</td>
            <td><span class="badge ${cls}" style="margin:0;padding:3px 9px;font-size:0.78rem;">${d.estado}</span></td>
          </tr>`;
        }).join('');

        document.getElementById('sync-status').textContent = 'En vivo • Última lectura: ' + new Date().toLocaleTimeString();
      } catch (err) {
        document.getElementById('sync-status').textContent = 'Reconectando con servidor...';
      }
    }

    setInterval(refrescarDatos, 1000);
    refrescarDatos();
  </script>
</body>
</html>"""


def consultar_llm(prompt_usuario, resumen_texto):
    """Envía el resumen de MongoDB a Groq o DeepSeek usando variables de entorno."""
    proveedor = os.getenv("AI_PROVIDER", "groq").strip().lower()

    if proveedor == "deepseek":
        api_key = os.getenv("DEEPSEEK_API_KEY", "").strip()
        url = "https://api.deepseek.com/chat/completions"
        modelo = os.getenv("AI_MODEL", "deepseek-chat").strip()
    else:
        proveedor = "groq"
        api_key = os.getenv("GROQ_API_KEY", "").strip()
        url = "https://api.groq.com/openai/v1/chat/completions"
        modelo = os.getenv("AI_MODEL", "llama-3.3-70b-versatile").strip()

    if not api_key:
        raise ValueError(f"Falta la variable de entorno para {proveedor.upper()}.")

    headers = {
        "Authorization": f"Bearer {api_key}",
        "Content-Type": "application/json",
    }
    payload = {
        "model": modelo,
        "temperature": 0.2,
        "max_tokens": 350,
        "messages": [
            {
                "role": "system",
                "content": (
                    "Eres un asistente técnico de monitoreo de vibraciones IoT. "
                    "Responde en español, de forma breve y práctica (máximo 6 líneas), "
                    "basándote únicamente en las métricas reales de MongoDB entregadas. "
                    "El umbral de movimiento es 1.50 m/s²."
                ),
            },
            {
                "role": "user",
                "content": f"Datos recientes de MongoDB:\n{resumen_texto}\n\nConsulta: {prompt_usuario}",
            },
        ],
    }

    resp = requests.post(url, headers=headers, json=payload, timeout=20)
    if resp.status_code != 200:
        raise RuntimeError(f"Error HTTP {resp.status_code} de {proveedor}: {resp.text[:200]}")

    texto = resp.json()["choices"][0]["message"]["content"].strip()
    return proveedor, modelo, texto


@app.route("/api/ia/diagnosticar", methods=["POST"])
def diagnosticar_con_ia():
    """Consulta lecturas recientes de MongoDB y solicita un diagnóstico a Groq."""
    body = request.get_json(silent=True) or {}
    pregunta = str(body.get("pregunta", "")).strip() or (
        "Analiza el estado general de ambos nodos, destaca picos o alertas y recomienda si revisar el equipo."
    )

    lecturas = list(
        coleccion_lecturas.find().sort("timestamp_recepcion", -1).limit(30)
    )
    alertas = list(
        coleccion_alertas.find().sort("timestamp", -1).limit(5)
    )

    if not lecturas:
        return jsonify({"error": "No hay lecturas aún en MongoDB para analizar."}), 404

    stats_por_nodo = {}
    for doc in lecturas:
        nodo = doc.get("nodo_id", "desconocido")
        vib = float(doc.get("vibracion_neta", 0.0))
        est = doc.get("estado", "Estable")
        s = stats_por_nodo.setdefault(
            nodo, {"cantidad": 0, "suma": 0.0, "max": 0.0, "en_movimiento": 0}
        )
        s["cantidad"] += 1
        s["suma"] += vib
        s["max"] = max(s["max"], vib)
        if est == "En Movimiento":
            s["en_movimiento"] += 1

    lineas_resumen = []
    resumen_json = {}
    for nodo, s in stats_por_nodo.items():
        promedio = round(s["suma"] / s["cantidad"], 2)
        pico = round(s["max"], 2)
        resumen_json[nodo] = {
            "muestras": s["cantidad"],
            "promedio_ms2": promedio,
            "pico_ms2": pico,
            "eventos_movimiento": s["en_movimiento"],
        }
        lineas_resumen.append(
            f"- {nodo}: {s['cantidad']} muestras, promedio {promedio} m/s², "
            f"pico {pico} m/s², {s['en_movimiento']} lecturas 'En Movimiento'."
        )

    lineas_resumen.append(f"- Alertas correlacionadas recientes (multi-nodo): {len(alertas)}")
    if alertas:
        ultima = alertas[0]
        hora_alerta = datetime.fromtimestamp(
            ultima.get("timestamp", 0), timezone.utc
        ).strftime("%H:%M:%S UTC")
        lineas_resumen.append(
            f"  Última alerta: {hora_alerta}, nodos={ultima.get('nodos_involucrados')}, "
            f"vibración={ultima.get('vibracion_disparadora')} m/s²."
        )

    try:
        proveedor, modelo, diagnostico = consultar_llm(
            pregunta, "\n".join(lineas_resumen)
        )
    except ValueError as e:
        return jsonify({"error": str(e)}), 400
    except Exception as e:
        return jsonify({"error": f"Fallo al consultar IA: {str(e)}"}), 502

    return jsonify({
        "proveedor": proveedor,
        "modelo": modelo,
        "resumen_datos": resumen_json,
        "alertas_recientes": len(alertas),
        "diagnostico": diagnostico,
    }), 200


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=False)
