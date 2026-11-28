#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ESP_Mail_Client.h>
#include <DFRobotDFPlayerMini.h>
#include <time.h>
#include <ArduinoJson.h>
#include <Preferences.h>

// =====================================
// CONFIGURACION FIREBASE
// =====================================

#define FIREBASE_API_KEY ""
#define FIREBASE_DATABASE_URL ""
#define FIREBASE_EMAIL ""
#define FIREBASE_PASSWORD ""

// =====================================
// CONFIGURACION WIFI
// =====================================

#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// =====================================
// CONFIGURACION GMAIL
// =====================================

#define SMTP_HOST "smtp.gmail.com"
#define SMTP_PORT 465

#define EMAIL_REMITENTE ""
#define EMAIL_PASSWORD ""
#define EMAIL_DESTINATARIO ""

// =====================================
// CONFIGURACION DE PINES
// =====================================

const int reed[7] = {13, 14, 16, 17, 18, 19, 21};
const int leds[7] = {22, 23, 27, 32, 33, 4, 15};
const int botones[4] = {34, 35, 36, 39};

const char* dias[7] = {
  "Lunes", "Martes", "Miercoles",
  "Jueves", "Viernes", "Sabado", "Domingo"
};

const char* clavesDia[7] = {
  "lunes", "martes", "miercoles",
  "jueves", "viernes", "sabado", "domingo"
};

const char* estados[4] = {
  "Me siento bien",
  "Me siento regular",
  "Me siento mal",
  "El medicamento me cayo mal"
};

const char* claves[4] = {
  "bien", "regular", "mal", "efecto"
};

// =====================================
// CONFIGURACION AUDIO Y CORREO
// =====================================

HardwareSerial audioSerial(2);
DFRobotDFPlayerMini reproductor;
bool audioDisponible = false;


// =====================================
// ANTIRREBOTE
// =====================================

const unsigned long antirrebote = 40;

int estadoReed[7], lecturaReed[7];
unsigned long cambioReed[7] = {0};

int estadoBoton[4], lecturaBoton[4];
unsigned long cambioBoton[4] = {0};

// =====================================
// COLA DE EVENTOS
// =====================================

const int MAX_EVENTOS = 20;

struct Evento {
  int tipo;
  unsigned long long timestamp;
  bool correoEnviado;
  bool firebaseGuardado;
  bool historialGuardado;
};

Evento cola[MAX_EVENTOS];

int inicioCola = 0;
int finCola = 0;
int cantidadEventos = 0;

unsigned long ultimoIntento = 0;
const unsigned long intervaloReintento = 30000;

bool intentarAhora = true;

String firebaseToken = "";
unsigned long tokenVenceEn = 0;
unsigned long ultimoWiFi = 0;

// =====================================
// REPRODUCIR AUDIO
// =====================================

void reproducirAudio(int numero) {
  if (!audioDisponible || numero < 1 || numero > 12) return;

  reproductor.playMp3Folder(numero);

  Serial.printf("[AUDIO] P%d\n", numero);
}

// =====================================
// CONEXION WIFI
// =====================================

void conectarWiFi() {

  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("[WIFI] Conectando");

  unsigned long inicio = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - inicio < 15000) {

    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {

    Serial.print("[WIFI] IP: ");
    Serial.println(WiFi.localIP());

    configTime(
      -6 * 3600,
      0,
      "pool.ntp.org",
      "time.nist.gov"
    );

  } else {

    Serial.println("[WIFI] Sin conexion");
  }
}

// =====================================
// FECHA Y HORA
// =====================================

unsigned long long tiempoActualMs() {

  time_t ahora = time(nullptr);

  if (ahora < 1700000000) return 0;

  struct timeval tv;
  gettimeofday(&tv, nullptr);

  return (unsigned long long)tv.tv_sec * 1000ULL
         + tv.tv_usec / 1000ULL;
}

// =====================================
// EXTRAER CAMPO JSON
// =====================================

String campoJSON(const String& json, const String& clave) {

  String patron = "\"" + clave + "\"";

  int p = json.indexOf(patron);
  if (p < 0) return "";

  p = json.indexOf(':', p + patron.length());
  if (p < 0) return "";

  p = json.indexOf('"', p + 1);
  if (p < 0) return "";

  int fin = json.indexOf('"', p + 1);
  if (fin < 0) return "";

  return json.substring(p + 1, fin);
}

// =====================================
// AUTENTICACION FIREBASE
// =====================================

bool autenticarFirebase() {

  if (WiFi.status() != WL_CONNECTED) return false;

  if (firebaseToken.length() &&
      (long)(tokenVenceEn - millis()) > 0) {

    return true;
  }

  WiFiClientSecure cliente;

  // Solo para pruebas del prototipo.
  cliente.setInsecure();

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(15000);

  String url = String(
    "https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key="
  ) + FIREBASE_API_KEY;

  if (!http.begin(cliente, url)) return false;

  http.addHeader("Content-Type", "application/json");

  String cuerpo = String("{\"email\":\"") +
                  FIREBASE_EMAIL +
                  "\",\"password\":\"" +
                  FIREBASE_PASSWORD +
                  "\",\"returnSecureToken\":true}";

  int codigo = http.POST(cuerpo);

  String respuesta = http.getString();

  http.end();
  cliente.stop();

  if (codigo != 200) {

    Serial.printf(
      "[FIREBASE] Error autenticacion HTTP %d: %s\n",
      codigo,
      respuesta.c_str()
    );

    firebaseToken = "";

    return false;
  }

  firebaseToken = campoJSON(respuesta, "idToken");

  String expires = campoJSON(respuesta, "expiresIn");

  unsigned long duracion = expires.toInt();

  if (duracion < 120) duracion = 3600;

  tokenVenceEn = millis() + (duracion - 60) * 1000UL;

  if (!firebaseToken.length()) return false;

  Serial.println("[FIREBASE] Autenticado como ESP32");

  return true;
}

// =====================================
// GUARDAR EMOCIONES EN FIREBASE
// =====================================

bool guardarEmocion(
  int tipo,
  unsigned long long timestamp
) {

  if (tipo < 0 || tipo > 3 || timestamp == 0)
    return false;

  if (!autenticarFirebase()) return false;

  WiFiClientSecure cliente;
  cliente.setInsecure();

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(15000);

  String url = String(FIREBASE_DATABASE_URL)
               + "/emociones.json?auth="
               + firebaseToken;

  if (!http.begin(cliente, url)) return false;

  http.addHeader("Content-Type", "application/json");

  char tsBuffer[24];

  snprintf(
    tsBuffer,
    sizeof(tsBuffer),
    "%llu",
    timestamp
  );

  String json = String("{\"emocion\":\"")
                + claves[tipo]
                + "\",\"timestamp\":"
                + tsBuffer
                + "}";

  int codigo = http.POST(json);

  String respuesta = http.getString();

  http.end();
  cliente.stop();

  if (codigo == 200) {

    Serial.printf(
      "[FIREBASE] Registrado: %s\n",
      claves[tipo]
    );

    return true;
  }

  Serial.printf(
    "[FIREBASE] Error escritura HTTP %d: %s\n",
    codigo,
    respuesta.c_str()
  );

  if (codigo == 401) firebaseToken = "";

  return false;
}

// =====================================
// GUARDAR HISTORIAL DE CORREOS
// =====================================

bool guardarHistorialCorreo(
  int tipo,
  unsigned long long timestamp, String motivoExtra
) {

  if (tipo < 0 || (tipo > 4 && tipo != 12) || timestamp == 0)
    return false;

  if (!autenticarFirebase()) return false;

  const char* motivos[5] = {

    "Me siento bien",
    "Me siento regular",
    "Me siento mal",
    "El medicamento me cayo mal",
    "Correo de prueba"
  };

  WiFiClientSecure cliente;
  cliente.setInsecure();

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(15000);

  String url = String(FIREBASE_DATABASE_URL)
               + "/correos.json?auth="
               + firebaseToken;

  if (!http.begin(cliente, url)) return false;

  http.addHeader("Content-Type", "application/json");

  char tsBuffer[24];

  snprintf(
    tsBuffer,
    sizeof(tsBuffer),
    "%llu",
    timestamp
  );

  String json = String("{\"motivo\":\"")
                + (tipo == 12 ? motivoExtra : String(motivos[tipo]))
                + "\",\"estado\":\"Aceptado por SMTP\""
                + ",\"timestamp\":"
                + tsBuffer
                + "}";

  int codigo = http.POST(json);

  String respuesta = http.getString();

  http.end();
  cliente.stop();

  if (codigo == 200) {

    Serial.println(
      "[HISTORIAL] Correo registrado en Firebase"
    );

    return true;
  }

  Serial.printf(
    "[HISTORIAL] Error HTTP %d: %s\n",
    codigo,
    respuesta.c_str()
  );

  if (codigo == 401) firebaseToken = "";

  return false;
}

// =====================================
// NUEVO: GUARDAR APERTURAS EN FIREBASE
// =====================================

bool guardarApertura(
  int dia,
  unsigned long long timestamp
) {

  if (dia < 0 || dia >= 7 || timestamp == 0)
    return false;

  if (!autenticarFirebase()) return false;

  WiFiClientSecure cliente;
  cliente.setInsecure();

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(15000);

  String url = String(FIREBASE_DATABASE_URL)
               + "/aperturas.json?auth="
               + firebaseToken;

  if (!http.begin(cliente, url)) return false;

  http.addHeader("Content-Type", "application/json");

  char tsBuffer[24];

  snprintf(
    tsBuffer,
    sizeof(tsBuffer),
    "%llu",
    timestamp
  );

  String json = String("{\"dia\":\"")
                + clavesDia[dia]
                + "\",\"timestamp\":"
                + tsBuffer
                + "}";

  int codigo = http.POST(json);

  String respuesta = http.getString();

  http.end();
  cliente.stop();

  if (codigo == 200) {

    Serial.printf(
      "[APERTURA] Registrada: %s\n",
      dias[dia]
    );

    return true;
  }

  if (codigo == 401) firebaseToken = "";

  Serial.printf(
    "[APERTURA] Error HTTP %d: %s\n",
    codigo,
    respuesta.c_str()
  );

  return false;
}

// =====================================
// ENVIAR CORREO ELECTRONICO
// =====================================

bool enviarCorreo(int tipo, String asuntoExtra, String mensajeExtra) {

  if (WiFi.status() != WL_CONNECTED)
    return false;

  String asunto, mensaje;

  if (tipo == 12) {
    asunto = asuntoExtra;
    mensaje = mensajeExtra;
  } else if (tipo == 0) {

    asunto = "Estado positivo - Pastillero Inteligente";

    mensaje =
      "PASTILLERO INTELIGENTE\n\n"
      "El usuario presiono el boton VERDE.\n"
      "Estado: ME SIENTO BIEN.\n\n"
      "Mensaje generado automaticamente.";

  } else if (tipo == 1) {

    asunto = "Estado regular - Pastillero Inteligente";

    mensaje =
      "PASTILLERO INTELIGENTE\n\n"
      "El usuario presiono el boton AMARILLO.\n"
      "Estado: ME SIENTO REGULAR.\n"
      "Se recomienda consultar como se encuentra.\n\n"
      "Mensaje generado automaticamente.";

  } else if (tipo == 2) {

    asunto = "ALERTA - Pastillero Inteligente";

    mensaje =
      "ALERTA DEL PASTILLERO INTELIGENTE\n\n"
      "El usuario presiono el boton ROJO.\n"
      "Estado: ME SIENTO MAL.\n"
      "Se recomienda comunicarse con la persona.\n\n"
      "Mensaje generado automaticamente.";

  } else if (tipo == 3) {

    asunto = "ALERTA MEDICAMENTO - Pastillero";

    mensaje =
      "ALERTA DEL PASTILLERO INTELIGENTE\n\n"
      "El usuario presiono el boton AZUL.\n"
      "Estado: EL MEDICAMENTO ME CAYO MAL.\n"
      "Se recomienda contactar a la persona "
      "y consultar a un profesional de salud.\n\n"
      "Mensaje generado automaticamente.";

  } else if (tipo == 4) {

    asunto = "Prueba - Pastillero Inteligente";

    mensaje =
      "Este es un correo de prueba enviado desde el ESP32.";

  } else {

    return false;
  }

  SMTPSession smtp;
  ESP_Mail_Session session;

  session.server.host_name = SMTP_HOST;
  session.server.port = SMTP_PORT;

  session.login.email = EMAIL_REMITENTE;
  session.login.password = EMAIL_PASSWORD;
  session.login.user_domain = "";

  SMTP_Message correo;

  correo.sender.name = "Pastillero Inteligente";
  correo.sender.email = EMAIL_REMITENTE;

  correo.subject = asunto.c_str();

  correo.addRecipient(
    "Familiar",
    EMAIL_DESTINATARIO
  );

  correo.text.content = mensaje.c_str();
  correo.text.charSet = "utf-8";

  correo.text.transfer_encoding =
    Content_Transfer_Encoding::enc_7bit;

  MailClient.networkReconnect(true);

  if (!smtp.connect(&session)) {

    Serial.printf(
      "[EMAIL] Error conexion: %s\n",
      smtp.errorReason().c_str()
    );

    smtp.closeSession();

    return false;
  }

  bool enviado = MailClient.sendMail(&smtp, &correo);

  if (enviado) {

    Serial.println("[EMAIL] Aceptado por SMTP");

  } else {

    Serial.printf(
      "[EMAIL] Error: %s\n",
      smtp.errorReason().c_str()
    );
  }

  smtp.closeSession();

  return enviado;
}

// =====================================
// AGREGAR EVENTOS A LA COLA
// =====================================

void agregarEvento(int tipo) {

  if (cantidadEventos >= MAX_EVENTOS) {

    Serial.println(
      "[COLA] LLENA: evento no almacenado"
    );

    return;
  }

  unsigned long long ts = tiempoActualMs();

  if (!ts) {

    Serial.println("[RELOJ] Sin sincronizar");
  }

  cola[finCola] = {
    tipo,
    ts,
    false,
    false,
    false
  };

  finCola = (finCola + 1) % MAX_EVENTOS;

  cantidadEventos++;

  intentarAhora = true;

  Serial.printf(
    "[COLA] Nuevo evento tipo %d, pendientes %d\n",
    tipo,
    cantidadEventos
  );
}

// =====================================
// PROCESAR EVENTOS PENDIENTES
// =====================================

void procesarEventos() {

  if (!cantidadEventos) return;

  if (!intentarAhora &&
      millis() - ultimoIntento < intervaloReintento)
    return;

  intentarAhora = false;

  ultimoIntento = millis();

  if (WiFi.status() != WL_CONNECTED)
    conectarWiFi();

  if (WiFi.status() != WL_CONNECTED)
    return;

  Evento &e = cola[inicioCola];

  // =====================================
  // NUEVO: PROCESAR APERTURAS
  // Tipos 5 a 11 = lunes a domingo
  // =====================================

  if (e.tipo >= 5 && e.tipo <= 11) {

    if (guardarApertura(e.tipo - 5, e.timestamp)) {

      inicioCola = (inicioCola + 1) % MAX_EVENTOS;

      cantidadEventos--;

      intentarAhora = true;

      Serial.printf(
        "[COLA] Apertura completada. Pendientes: %d\n",
        cantidadEventos
      );

    } else {

      Serial.println(
        "[COLA] Apertura pendiente; reintento en 30 segundos"
      );
    }

    return;
  }

  // Guardar emocion

  if (!e.firebaseGuardado && e.tipo < 4) {

    unsigned long long ts =
      e.timestamp ? e.timestamp : tiempoActualMs();

    if (ts)
      e.firebaseGuardado = guardarEmocion(e.tipo, ts);

  } else if (e.tipo == 4) {

    e.firebaseGuardado = true;
  }

  // Enviar correo

  if (!e.correoEnviado) {

    e.correoEnviado = enviarCorreo(e.tipo, "", "");
  }

  // Guardar historial de correo

  if (e.correoEnviado && !e.historialGuardado) {

    unsigned long long ts =
      e.timestamp ? e.timestamp : tiempoActualMs();

    if (ts)
      e.historialGuardado =
        guardarHistorialCorreo(e.tipo, ts, "");
  }

  // Eliminar evento completado

  if (e.firebaseGuardado &&
      e.correoEnviado &&
      e.historialGuardado) {

    inicioCola = (inicioCola + 1) % MAX_EVENTOS;

    cantidadEventos--;

    intentarAhora = true;

    Serial.printf(
      "[COLA] Evento completado. Pendientes: %d\n",
      cantidadEventos
    );

  } else {

    Serial.println(
      "[COLA] Pendiente; reintento en 30 segundos"
    );
  }
}


// Recordatorios P1
bool recordatoriosActivos = false;
bool recordatorioPendiente = false;
bool inventarioP1Listo = false;
unsigned long versionAperturas = 0;
unsigned long ultimaRedLectura = 0;
unsigned long ultimoDiagnosticoP1 = 0;
const unsigned long pausaRedLectura = 3000UL;
unsigned long long cargaP1 = 0;
int dosisP1 = 0, tomasP1 = 0;
int inicialP1[7] = {}, aperturasP1[7] = {};
int diaPendienteP1 = -1;
int reproduccionesP1 = 0;
bool configuracionRecordatorios = false;
unsigned long ultimaConsultaRecordatorios = 0;
unsigned long ultimoP1 = 0;
unsigned long intervaloP1 = 300000UL;
const unsigned long consultaRecordatorios = 30000UL;
bool horariosP1[1440] = {false};
int ultimoDiaP1 = -1;
int ultimoMinutoRevisado = -1;
int ultimoMinutoActivado = -1;

bool audioP4Pendiente = false;
unsigned long tiempoAudioP3 = 0;
const unsigned long esperaAudioP4 = 30000UL;

// =====================================
// REVISAR SENSORES REED
// =====================================

void revisarReed() {

  for (int i = 0; i < 7; i++) {

    int lectura = digitalRead(reed[i]);

    if (lectura != lecturaReed[i]) {

      cambioReed[i] = millis();

      lecturaReed[i] = lectura;
    }

    if (millis() - cambioReed[i] >= antirrebote &&
        lectura != estadoReed[i]) {

      estadoReed[i] = lectura;

      digitalWrite(
        leds[i],
        lectura == HIGH ? HIGH : LOW
      );

      Serial.printf(
        "[REED] %s: %s\n",
        dias[i],
        lectura == HIGH
          ? "TAPA ABIERTA"
          : "TAPA CERRADA"
      );

      // Registrar solamente cuando se abre.

      if (lectura == HIGH) {

        versionAperturas++;
        if (inventarioP1Listo) aperturasP1[i]++;
        if (recordatorioPendiente && i == diaPendienteP1) {
          recordatorioPendiente = false;
          //time_t t = time(nullptr); struct tm lt; localtime_r(&t, &lt);
          //ultimoMinutoActivado = lt.tm_hour*60 + lt.tm_min;
          Serial.println("[P1] Recordatorio cancelado por apertura");
        }
        reproducirAudio(3);

tiempoAudioP3 = millis();
audioP4Pendiente = true;

        if (tiempoActualMs()) {

          agregarEvento(i + 5);

        } else {

          Serial.println(
            "[APERTURA] No registrada: reloj sin sincronizar"
          );
        }
      }
    }
  }
}

// =====================================
// REVISAR BOTONES DE EMOCIONES
// =====================================

void revisarBotones() {

  for (int i = 0; i < 4; i++) {

    int lectura = digitalRead(botones[i]);

    if (lectura != lecturaBoton[i]) {

      cambioBoton[i] = millis();

      lecturaBoton[i] = lectura;
    }

    if (millis() - cambioBoton[i] >= antirrebote &&
        lectura != estadoBoton[i]) {

      estadoBoton[i] = lectura;

      if (lectura == HIGH) {

        Serial.printf(
          "[BOTON] %s\n",
          estados[i]
        );

        reproducirAudio(i + 5);

        agregarEvento(i);
      }
    }
  }
}

// =====================================
// COMANDOS DEL MONITOR SERIE
// =====================================

void revisarMonitorSerie() {

  if (!Serial.available()) return;

  String comando = Serial.readStringUntil('\n');

  comando.trim();
  comando.toUpperCase();

  if (comando == "TEST") {

    agregarEvento(4);

  } else if (comando.startsWith("P")) {

    int n = comando.substring(1).toInt();

    if (n >= 1 && n <= 12)
      reproducirAudio(n);
  }
}

// =====================================
// SETUP
// =====================================


// ALERTAS DE INVENTARIO (una por carga y tipo)
Preferences alertas;
bool memoriaAlertas = false;
unsigned long ultimaRevision = 0;
unsigned long long cargaAlertas = 0;
uint16_t enviadas = 0, historiales = 0;


bool leerFirebase(const String& ruta, JsonDocument& doc) {

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[ALERTAS] WiFi desconectado");
    return false;
  }

  if (!autenticarFirebase()) {
    Serial.println("[ALERTAS] Error de autenticacion");
    return false;
  }

  WiFiClientSecure cliente;
  cliente.setInsecure();
  cliente.setHandshakeTimeout(15);

  HTTPClient http;

  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(15000);

  String url = String(FIREBASE_DATABASE_URL) + ruta;

  url += (ruta.indexOf('?') >= 0 ? "&auth=" : "?auth=");
  url += firebaseToken;

  Serial.print("[ALERTAS] Consultando: ");
  Serial.println(ruta);

  Serial.printf(
    "[MEMORIA] Libre: %u bytes\n",
    ESP.getFreeHeap()
  );

  if (!http.begin(cliente, url)) {
    ultimaRedLectura = millis();
    return false;
  }

  int codigo = http.GET();
  bool ok = false;

  if (codigo == 200) {

    String cuerpo = http.getString();

    Serial.printf(
      "[HTTP] Bytes recibidos: %u\n",
      (unsigned int)cuerpo.length()
    );

    Serial.printf(
      "[HTTP] Tamano esperado: %d\n",
      http.getSize()
    );

    if (cuerpo.length() > 0 &&
        (http.getSize() < 0 ||
         cuerpo.length() == (unsigned int)http.getSize())) {

      doc.clear();

      DeserializationError error =
        deserializeJson(doc, cuerpo);

      if (!error) {
        Serial.println("[ALERTAS] Lectura correcta");
        ok = true;
      } else {
        Serial.print("[ALERTAS] Error JSON: ");
        Serial.println(error.c_str());
      }

    } else {
      Serial.println("[HTTP] Respuesta vacia o incompleta");
    }

  } else {

    if (codigo == 401) firebaseToken = "";

    Serial.printf("[ALERTAS] Codigo HTTP: %d\n", codigo);

    if (codigo < 0) {
      Serial.println(HTTPClient::errorToString(codigo));
    }
  }

  http.end();
  cliente.stop();

  ultimaRedLectura = millis();

  return ok;
}


void emitirAlerta(int bit, const String& motivo, const String& mensaje) {
  uint16_t marca = 1U << bit;
  if (!(enviadas & marca)) {
    if (!enviarCorreo(12, motivo + " - Pastillero", mensaje)) return;
    enviadas |= marca;
    if (!alertas.putUShort("enviadas", enviadas)) Serial.println("[ALERTAS] Error guardando memoria");
    return; // Registrar historial en la siguiente revision, sin repetir SMTP.
  }
  if (!(historiales & marca)) {
    if (guardarHistorialCorreo(12, tiempoActualMs(), motivo)) {
      historiales |= marca;
      alertas.putUShort("historiales", historiales);
    }
  }
}

void revisarInventario() {
  static int fase = 0;
  static JsonDocument plan;
  static unsigned long versionInicio = 0;
  static unsigned long long inicio = 0;
  static int dosis = 0, tomas = 0, iniciales[7], conteos[7];
  if (WiFi.status() != WL_CONNECTED || !tiempoActualMs()) return;
  if (millis() - ultimaRedLectura < pausaRedLectura) return;
  if (fase && versionInicio != versionAperturas) { fase = 0; plan.clear(); }
  if (fase == 0) {
    if (ultimaRevision && millis() - ultimaRevision < (inventarioP1Listo ? 60000UL : 10000UL)) return;
    ultimaRevision = millis();
    plan.clear();
    if (!leerFirebase("/medicamento.json", plan)) return;
    if (!plan.is<JsonObject>()) { inventarioP1Listo = false; return; }
    inicio = plan["inicio"].as<unsigned long long>();
    dosis = plan["dosis"] | 0; tomas = plan["tomas"] | 0;
    if (inicio != cargaP1) inventarioP1Listo = false;
    if (!inicio || dosis < 1 || dosis > 100 || tomas < 1 || tomas > 24) return;
    for (int i=0;i<7;i++) {
      if (!plan["cantidades"][clavesDia[i]].is<int>()) return;
      iniciales[i] = plan["cantidades"][clavesDia[i]].as<int>();
      if (iniciales[i]<0 || iniciales[i]>1000) return;
    }
    versionInicio = versionAperturas;
    fase = 1; return;
  }
  if (fase == 1) {
    JsonDocument eventos;
    
    char inicioBuffer[24];

snprintf(
  inicioBuffer,
  sizeof(inicioBuffer),
  "%llu",
  inicio + 1ULL
);

String rutaAperturas =
  String("/aperturas.json?orderBy=%22timestamp%22&startAt=")
  + inicioBuffer;

if (!leerFirebase(rutaAperturas, eventos)) {
  inventarioP1Listo = false;
  fase = 0;
  plan.clear();
  return;
}

    if (!eventos.isNull() && !eventos.is<JsonObject>()) { fase=0; return; }
    memset(conteos, 0, sizeof(conteos));
    for (JsonPair par : eventos.as<JsonObject>()) {
      JsonVariant e = par.value();
      if (e["timestamp"].as<unsigned long long>() <= inicio) continue;
      const char* dia = e["dia"] | "";
      for (int i=0;i<7;i++) if (!strcmp(dia, clavesDia[i])) conteos[i]++;
    }
    fase = 2; return;
  }
  JsonDocument actual;
  if (!leerFirebase("/medicamento.json", actual)) return;
  fase = 0;
  if (actual["inicio"].as<unsigned long long>() != inicio) { inventarioP1Listo=false; return; }
  ultimaRevision = millis();
  cargaP1 = inicio;
  dosisP1 = dosis; tomasP1 = tomas;
  memcpy(inicialP1, iniciales, sizeof(inicialP1));
  memcpy(aperturasP1, conteos, sizeof(aperturasP1));
  inventarioP1Listo = true;
  Serial.println("[P1] Inventario listo");
  if (!memoriaAlertas) return;
  if (cargaAlertas != inicio) {
    if (!alertas.putUShort("enviadas", 0) || !alertas.putUShort("historiales", 0) || !alertas.putULong64("carga", inicio)) return;
    cargaAlertas = inicio; enviadas = historiales = 0;
  }
  int restantes = 0;
  for (int i=0;i<7;i++) restantes += max(0, iniciales[i] - conteos[i]*dosis);
  float duracion = float(restantes)/(tomas*dosis);
  String base = String("Medicamento: ") + (plan["nombre"] | "Sin nombre") + "\nPastillas restantes estimadas: " + String(restantes) + "\nDias estimados: " + String(duracion,2) + "\nVerifique las existencias fisicas. Las aperturas no confirman la ingesta.\n";
  plan.clear();
  actual.clear();
  Serial.printf("[MEMORIA] Antes de alerta: %u, bloque mayor: %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  if ((restantes == 0 || (enviadas & 2)) && !(historiales & 2)) { emitirAlerta(1,"Inventario agotado",base); return; }
  if (((restantes > 0 && duracion <= 2) || (enviadas & 1)) && !(historiales & 1)) { emitirAlerta(0,"Inventario bajo",base); return; }
  for (int i=0;i<7;i++) {
    if ((conteos[i] > iniciales[i]/dosis || (enviadas & (1U << (i+2)))) && !(historiales & (1U << (i+2)))) {
      emitirAlerta(i+2,String("Aperturas excesivas: ")+dias[i],base+"Compartimiento: "+dias[i]+"\nAperturas previstas: "+String(iniciales[i]/dosis)+"\nAperturas registradas: "+String(conteos[i]));
      return;
    }
  }
  Serial.printf("[INVENTARIO] Restantes: %d, dias: %.2f\n", restantes, duracion);
}

// Consulta la configuracion sin bloquear deliberadamente con delay().
void cargarRecordatorios() {
  if (millis() - ultimaRedLectura < pausaRedLectura) return;
  if (WiFi.status() != WL_CONNECTED) return;
  if (configuracionRecordatorios && millis() - ultimaConsultaRecordatorios < consultaRecordatorios) return;
  if (!configuracionRecordatorios && ultimaConsultaRecordatorios != 0 && millis() - ultimaConsultaRecordatorios < consultaRecordatorios) return;
  ultimaConsultaRecordatorios = millis();
  JsonDocument doc;
  if (!leerFirebase("/recordatorios.json", doc)) return;
  int intervalo = doc["intervalo"] | 0;
  bool nuevos[1440] = {false};
  bool valido = doc["activo"].is<bool>() && intervalo >= 5 && intervalo <= 15;
  JsonVariant horarios = doc["horarios"];
  if (!horarios.is<JsonObject>() && !horarios.is<JsonArray>()) valido = false;
  auto agregarHora = [&](JsonVariant v) {
    const char* h = v.as<const char*>();
    if (!h || strlen(h) != 5 || h[2] != ':' || h[0] < '0' || h[0] > '9' || h[1] < '0' || h[1] > '9' || h[3] < '0' || h[3] > '9' || h[4] < '0' || h[4] > '9') return;
    int hora = (h[0]-'0')*10+h[1]-'0';
    int minuto = (h[3]-'0')*10+h[4]-'0';
    if (hora < 24 && minuto < 60) nuevos[hora*60+minuto] = true;
  };
  if (valido) {
    if (horarios.is<JsonObject>()) for (JsonPair p : horarios.as<JsonObject>()) agregarHora(p.value());
    else for (JsonVariant v : horarios.as<JsonArray>()) agregarHora(v);
  }
  memcpy(horariosP1, nuevos, sizeof(horariosP1));
  recordatoriosActivos = valido && doc["activo"].as<bool>();
  if (valido) intervaloP1 = (unsigned long)intervalo * 60000UL;
  if (!recordatoriosActivos) recordatorioPendiente = false;
  configuracionRecordatorios = true;
  Serial.printf("[P1] Configuracion: %s\n", recordatoriosActivos ? "ACTIVA" : "INACTIVA");
}

void revisarRecordatorios() {
  if (!recordatoriosActivos || !audioDisponible || !tiempoActualMs()) return;
  time_t ahora = time(nullptr);
  struct tm local;
  localtime_r(&ahora, &local);
  int dia = (local.tm_year + 1900)*1000 + local.tm_yday;
  int minuto = local.tm_hour*60 + local.tm_min;
  int compartimiento = (local.tm_wday + 6) % 7;
  if (recordatorioPendiente && diaPendienteP1 != compartimiento) recordatorioPendiente = false;
  if (millis() - ultimoDiagnosticoP1 >= 15000UL) {
    ultimoDiagnosticoP1 = millis();
    Serial.printf("[P1] Hora %02d:%02d:%02d | %s | Inventario: %s\n", local.tm_hour, local.tm_min, local.tm_sec, dias[compartimiento], inventarioP1Listo ? "LISTO" : "PENDIENTE");
  }
  if (!inventarioP1Listo) return;
  bool disponible = inicialP1[compartimiento] - aperturasP1[compartimiento]*dosisP1 >= dosisP1 && aperturasP1[compartimiento] < tomasP1;
  if (!disponible) recordatorioPendiente = false;
  if (dia != ultimoDiaP1) { ultimoMinutoActivado = -1; ultimoMinutoRevisado = -1; }
  int desde = (dia == ultimoDiaP1 && ultimoMinutoRevisado >= 0 && minuto >= ultimoMinutoRevisado && minuto - ultimoMinutoRevisado <= 2) ? ultimoMinutoRevisado : minuto;
  ultimoDiaP1 = dia;
  ultimoMinutoRevisado = minuto;
  for (int m = desde; m <= minuto; m++) {
    if (m <= ultimoMinutoActivado) continue;
    if (horariosP1[m] && !disponible) { ultimoMinutoActivado = m; Serial.println("[P1] Sin dosis estimada disponible"); }
    if (horariosP1[m] && disponible) {
      ultimoMinutoActivado = m;
      diaPendienteP1 = compartimiento;
      reproduccionesP1 = 0;
      recordatorioPendiente = true;
      ultimoP1 = millis() - intervaloP1;
    }
  }
  if (recordatorioPendiente && !audioP4Pendiente && millis() - ultimoP1 >= intervaloP1) {
    if (reproduccionesP1 >= 4) {
      recordatorioPendiente = false;
      Serial.println("[P1] Limite de repeticiones alcanzado");
      return;
    }
    reproducirAudio(1);
    reproduccionesP1++;
    ultimoP1 = millis();
    Serial.println("[P1] Recordatorio de medicamento");
  }
}

void setup() {
  memoriaAlertas = alertas.begin("inventario", false);
  if (memoriaAlertas) {
    cargaAlertas = alertas.getULong64("carga", 0);
    enviadas = alertas.getUShort("enviadas", 0);
    historiales = alertas.getUShort("historiales", 0);
  }

  Serial.begin(115200);

  delay(500);

  Serial.println(
    "=== PASTILLERO INTELIGENTE + INVENTARIO ==="
  );

  // Configurar sensores y LED

  for (int i = 0; i < 7; i++) {

    pinMode(reed[i], INPUT_PULLUP);

    digitalWrite(leds[i], LOW);

    pinMode(leds[i], OUTPUT);

    estadoReed[i] =
      lecturaReed[i] =
        digitalRead(reed[i]);

    digitalWrite(
      leds[i],
      estadoReed[i] == HIGH ? HIGH : LOW
    );
  }

  // Configurar botones

  for (int i = 0; i < 4; i++) {

    pinMode(botones[i], INPUT);

    estadoBoton[i] =
      lecturaBoton[i] =
        digitalRead(botones[i]);
  }

  // Configurar DFPlayer Mini

  audioSerial.begin(
    9600,
    SERIAL_8N1,
    26,
    25
  );

  delay(1000);
  
  if (reproductor.begin(audioSerial)) {
    audioDisponible = true;
    reproductor.volume(15);
    delay(500);
    reproducirAudio(11);
  } else {
    Serial.println("[AUDIO] DFPlayer no detectado");
  }

  conectarWiFi();
  autenticarFirebase();
  Serial.println("[OK] Sistema listo");
  Serial.println("[OK] Control de inventario habilitado");
  Serial.println("[OK] TEST=correo; P1..P12=audios");
}

void revisarAudioP4() {

  if (audioP4Pendiente &&
      millis() - tiempoAudioP3 >= esperaAudioP4) {

    audioP4Pendiente = false;

    reproducirAudio(4);

    Serial.println("[AUDIO] Solicitud de estado emocional");
  }
}

// =====================================
// LOOP PRINCIPAL
// =====================================

void loop() {

  revisarReed();
  revisarBotones();
  revisarMonitorSerie();
  revisarAudioP4();
  revisarRecordatorios();
  procesarEventos();

  if (!cantidadEventos) {
    cargarRecordatorios();
    revisarInventario();
    revisarRecordatorios();
  }

  if (WiFi.status() != WL_CONNECTED &&
      millis() - ultimoWiFi > 60000) {

    ultimoWiFi = millis();

    conectarWiFi();
  }
}