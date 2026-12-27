#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <time.h>
#include <MPU9250_WE.h>

// =========================================================================
// 1. CONFIGURACIÓN DE RED Y NODO
// =========================================================================
const char* ssid      = "TU_WIFI";
const char* password  = "CONTRASEÑA_WIFI";
const char* serverUrl = "http://TU IP ELASTICA IDEALMENTE";
const char* nodoId    = "rak11200_fijo";


// =========================================================================
// 2. DEFINICIÓN DE HARDWARE WISBLOCK (RAK11200 + RAK1905)
// =========================================================================
#define MPU9250_ADDR 0x68   // Dirección I2C del chip MPU-9250
#define WB_IO2_PIN   34     // Habilita alimentación 3V3_S de los slots WisBlock
#ifndef LED_GREEN
  #define LED_GREEN 12
#endif
#ifndef LED_BLUE
  #define LED_BLUE 2
#endif

MPU9250_WE mpu = MPU9250_WE(MPU9250_ADDR);

// =========================================================================
// 3. PARÁMETROS DE DETECCIÓN Y TEMPORIZACIÓN NO BLOQUEANTE
// =========================================================================
const float GRAVEDAD_BASE     = 9.81;  // Aceleración estándar en reposo (m/s^2)
const float UMBRAL_VIBRACION  = 1.50;  // Desviación mínima (m/s^2) para alerta
const unsigned long INTERVALO = 1000;  // Envío cada 1000 ms (1 segundo)
unsigned long tiempoAnterior  = 0;

void setup() {
  Serial.begin(115200);
  delay(1000);

  // Configurar LEDs indicadores
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_BLUE, LOW);

  // Encender alimentación 3V3_S para el módulo RAK1905 en Slot A
  pinMode(WB_IO2_PIN, OUTPUT);
  digitalWrite(WB_IO2_PIN, HIGH);
  delay(200);

  // Inicializar bus I2C y sensor 9-Axis (MPU-9250)
  Wire.begin();
  if (!mpu.init()) {
    Serial.println("[ERROR] No se detecta el sensor RAK1905 (MPU-9250) en I2C 0x68.");
    while (1) { delay(1000); }
  }
  Serial.println("[OK] Sensor RAK1905 (9-Axis) inicializado correctamente.");

  // Calibración en reposo al arrancar (mantener la placa quieta al encender/resetear)
  Serial.println("Calibrando sensor en reposo...");
  delay(1000);
  mpu.autoOffsets();
  mpu.setAccRange(MPU9250_ACC_RANGE_4G);

  // Conexión a red Wi-Fi 2.4 GHz
  WiFi.begin(ssid, password);
  Serial.print("Conectando a WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\n[OK] WiFi conectado. IP local ESP32: " + WiFi.localIP().toString());

  // Sincronización de reloj UNIX mediante servidor NTP
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  Serial.print("Sincronizando reloj NTP");
  time_t ahora = time(nullptr);
  while (ahora < 1700000000) {
    delay(500);
    Serial.print(".");
    ahora = time(nullptr);
  }
  Serial.println("\n[OK] Hora UNIX sincronizada: " + String((long)ahora));
}

void loop() {
  unsigned long tiempoActual = millis();

  if (tiempoActual - tiempoAnterior >= INTERVALO) {
    tiempoAnterior = tiempoActual;

    // 1. Leer aceleración en unidades 'g' y convertir a m/s^2
    xyzFloat gVal = mpu.getGValues();
    float ax = gVal.x * GRAVEDAD_BASE;
    float ay = gVal.y * GRAVEDAD_BASE;
    float az = gVal.z * GRAVEDAD_BASE;

    // 2. Calcular magnitud total y aislar la vibración dinámica (sin gravedad)
    float magnitudTotal = sqrt((ax * ax) + (ay * ay) + (az * az));
    float vibracionNeta = abs(magnitudTotal - GRAVEDAD_BASE);

    // 3. Clasificar estado según umbral
    String estado = (vibracionNeta >= UMBRAL_VIBRACION) ? "En Movimiento" : "Estable";

    if (estado == "En Movimiento") {
      digitalWrite(LED_BLUE, HIGH);
      digitalWrite(LED_GREEN, LOW);
    } else {
      digitalWrite(LED_GREEN, HIGH);
      digitalWrite(LED_BLUE, LOW);
    }

    // 4. Construir JSON estandarizado
    time_t timestampUnix = time(nullptr);
    String jsonPayload = "{";
    jsonPayload += "\"nodo_id\":\"" + String(nodoId) + "\",";
    jsonPayload += "\"sensor\":\"IMU_9AXIS\",";
    jsonPayload += "\"timestamp_unix\":" + String((long)timestampUnix) + ",";
    jsonPayload += "\"ejes\":{";
    jsonPayload += "\"ax\":" + String(ax, 2) + ",";
    jsonPayload += "\"ay\":" + String(ay, 2) + ",";
    jsonPayload += "\"az\":" + String(az, 2);
    jsonPayload += "},";
    jsonPayload += "\"vibracion_neta\":" + String(vibracionNeta, 2) + ",";
    jsonPayload += "\"estado\":\"" + estado + "\"";
    jsonPayload += "}";

    // 5. Transmitir mediante HTTP POST
    if (WiFi.status() == WL_CONNECTED) {
      HTTPClient http;
      http.begin(serverUrl);
      http.addHeader("Content-Type", "application/json");

      int httpCode = http.POST(jsonPayload);
      Serial.println("Payload: " + jsonPayload + " | HTTP: " + String(httpCode));
      http.end();
    } else {
      Serial.println("[WARN] WiFi desconectado, reintentando...");
      WiFi.reconnect();
    }
  }
}
