package com.example.monitorvibraciones
import android.content.Context
import android.graphics.Color
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Bundle
import android.view.View
import android.widget.Button
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import org.json.JSONObject
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import java.util.concurrent.Executors
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sqrt

                //Programar el acelerómetro y el envío POST
class MainActivity : AppCompatActivity(), SensorEventListener {

    private lateinit var sensorManager: SensorManager
    private var acelerometro: Sensor? = null

    private lateinit var tvEstado: TextView
    private lateinit var tvVibracion: TextView
    private lateinit var tvEjes: TextView
    private lateinit var tvLogServidor: TextView
    private lateinit var tvAlertaMultiNodo: TextView
    private lateinit var btnControl: Button

    private var monitoreando = false
    private var ultimoEnvioMs = 0L

    // Constantes alineadas exactamente con el firmware del RAK11200 y Flask
    private val serverUrl = "http://3.224.253.17:5000/api/telemetria"
    private val intervaloEnvioMs = 1000L
    private val umbralVibracion = 1.50
    private val gravedad = 9.81

    // Hilo secundario para peticiones de red sin bloquear la pantalla
    private val executorRed = Executors.newSingleThreadExecutor()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        tvEstado = findViewById(R.id.tvEstado)
        tvVibracion = findViewById(R.id.tvVibracion)
        tvEjes = findViewById(R.id.tvEjes)
        tvLogServidor = findViewById(R.id.tvLogServidor)
        tvAlertaMultiNodo = findViewById(R.id.tvAlertaMultiNodo)
        btnControl = findViewById(R.id.btnControl)

        sensorManager = getSystemService(Context.SENSOR_SERVICE) as SensorManager
        acelerometro = sensorManager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)

        if (acelerometro == null) {
            tvLogServidor.text = "Error: Este dispositivo no tiene acelerómetro disponible."
            btnControl.isEnabled = false
        }

        btnControl.setOnClickListener {
            if (!monitoreando) iniciarMonitoreo() else detenerMonitoreo()
        }
    }

    private fun iniciarMonitoreo() {
        acelerometro?.let {
            sensorManager.registerListener(this, it, SensorManager.SENSOR_DELAY_NORMAL)
            monitoreando = true
            btnControl.text = "Detener Monitoreo"
            btnControl.setBackgroundColor(Color.parseColor("#EF4444"))
            tvLogServidor.text = "Estado AWS: Conectando con 3.224.253.17..."
        }
    }

    private fun detenerMonitoreo() {
        sensorManager.unregisterListener(this)
        monitoreando = false
        btnControl.text = "Iniciar Monitoreo en Vivo"
        btnControl.setBackgroundColor(Color.parseColor("#10B981"))
        tvEstado.text = "DETENIDO"
        tvEstado.setBackgroundColor(Color.parseColor("#334155"))
        tvEstado.setTextColor(Color.parseColor("#CBD5E1"))
        tvLogServidor.text = "Estado AWS: Transmisión pausada por el usuario."
    }

    override fun onSensorChanged(event: SensorEvent?) {
        if (event?.sensor?.type != Sensor.TYPE_ACCELEROMETER || !monitoreando) return

        val ax = event.values[0].toDouble()
        val ay = event.values[1].toDouble()
        val az = event.values[2].toDouble()

        // Misma fórmula física usada en el RAK11200 para aislar vibración frente a gravedad
        val magnitudTotal = sqrt(ax * ax + ay * ay + az * az)
        val vibracionNeta = abs(magnitudTotal - gravedad)
        val estadoActual = if (vibracionNeta >= umbralVibracion) "En Movimiento" else "Estable"

        // Actualizar interfaz local en tiempo real
        tvVibracion.text = String.format(Locale.US, "%.2f m/s²", vibracionNeta)
        tvEjes.text = String.format(Locale.US, "ax: %.2f | ay: %.2f | az: %.2f", ax, ay, az)
        tvEstado.text = estadoActual.uppercase(Locale.ROOT)

        if (estadoActual == "En Movimiento") {
            tvEstado.setBackgroundColor(Color.parseColor("#991B1B"))
            tvEstado.setTextColor(Color.parseColor("#FCA5A5"))
        } else {
            tvEstado.setBackgroundColor(Color.parseColor("#065F46"))
            tvEstado.setTextColor(Color.parseColor("#6EE7B7"))
        }

        // Control de envío no bloqueante cada 1000 ms
        val ahoraMs = System.currentTimeMillis()
        if (ahoraMs - ultimoEnvioMs >= intervaloEnvioMs) {
            ultimoEnvioMs = ahoraMs
            enviarTelemetriaAws(
                redondear(ax),
                redondear(ay),
                redondear(az),
                redondear(vibracionNeta),
                estadoActual,
                ahoraMs / 1000L
            )
        }
    }

    private fun redondear(valor: Double): Double = (valor * 100.0).roundToInt() / 100.0

    private fun enviarTelemetriaAws(
        ax: Double,
        ay: Double,
        az: Double,
        vibracionNeta: Double,
        estado: String,
        timestampUnix: Long
    ) {
        executorRed.execute {
            try {
                val ejesJson = JSONObject().apply {
                    put("ax", ax)
                    put("ay", ay)
                    put("az", az)
                }

                val payload = JSONObject().apply {
                    put("nodo_id", "android_movil")
                    put("sensor", "ACELEROMETRO_MOVIL")
                    put("timestamp_unix", timestampUnix)
                    put("ejes", ejesJson)
                    put("vibracion_neta", vibracionNeta)
                    put("estado", estado)
                }

                val url = URL(serverUrl)
                val conn = (url.openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    setRequestProperty("Content-Type", "application/json; charset=UTF-8")
                    connectTimeout = 4000
                    readTimeout = 4000
                    doOutput = true
                }

                OutputStreamWriter(conn.outputStream, Charsets.UTF_8).use { writer ->
                    writer.write(payload.toString())
                    writer.flush()
                }

                val codigoHttp = conn.responseCode
                val respuestaTexto = if (codigoHttp in 200..299) {
                    conn.inputStream.bufferedReader().use { it.readText() }
                } else {
                    ""
                }
                conn.disconnect()

                val alertaActiva = if (respuestaTexto.isNotEmpty()) {
                    JSONObject(respuestaTexto).optBoolean("alerta_correlacionada", false)
                } else {
                    false
                }

                runOnUiThread {
                    if (codigoHttp == 201) {
                        tvLogServidor.text = "Estado AWS: POST 201 OK (Guardado en MongoDB)"
                        tvLogServidor.setTextColor(Color.parseColor("#6EE7B7"))
                    } else {
                        tvLogServidor.text = "Estado AWS: Respuesta HTTP $codigoHttp"
                        tvLogServidor.setTextColor(Color.parseColor("#FBBF24"))
                    }
                    tvAlertaMultiNodo.visibility = if (alertaActiva) View.VISIBLE else View.GONE
                }
            } catch (e: Exception) {
                runOnUiThread {
                    tvLogServidor.text = "Error de red: ${e.message}"
                    tvLogServidor.setTextColor(Color.parseColor("#FCA5A5"))
                }
            }
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {
        // No requiere acción adicional
    }

    override fun onPause() {
        super.onPause()
        if (monitoreando) detenerMonitoreo()
    }
}