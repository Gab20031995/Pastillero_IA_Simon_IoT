// =====================================================================
//  Pastillero inteligente  v1.0  (ESP32 Dev Module)
//  Gabriel Corrales - Proyecto IPM
//
//  - Registra la toma diaria de la pastilla (sensor Hall en la tapa).
//  - Recordatorio 6:30 (L-V) / 8:30 (S-D), alarma, ayuno de 30 min,
//    aviso a Telegram, dosis omitida y posible doble dosis.
//  - Modo escritorio (solo cuando tu lo activas): agua cada 30 min y
//    estirarte cada 60 min, contados desde que inicias la sesion,
//    entre 7:00 (8:30 fin de semana) y 22:00.
//  - Ojos animados con figuras para cada alerta. Dormidos = todo apagado.
//  - Juego Simon, menu de 4 pantallas.
//  - Cada evento se guarda en una cola en la memoria (LittleFS) y se envia
//    por HTTPS a Google Apps Script -> Google Sheets (+ Telegram).
//
//  Librerias: Adafruit GFX Library, Adafruit ST7735 and ST7789 Library
//  Placa: ESP32 Dev Module.  Monitor Serie: 115200.
//  Ajustes (WiFi, URL, TOKEN, horarios): config.h
// =====================================================================

#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <time.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include "config.h"

// ---------------------------------------------------------------------
//  Pantalla (se dibuja en un lienzo en memoria y luego se envia completo
//  para que no parpadee)
// ---------------------------------------------------------------------
Adafruit_ST7735 tft(PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
GFXcanvas16 lienzo(160, 80);

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
const uint16_t NEGRO = 0x0000;
const uint16_t BLANCO = 0xFFFF;
uint16_t C_OJO, C_ALERTA, C_ROJO, C_AZUL, C_AGUA, C_VERDE, C_NARANJA, C_GRIS, C_CAFE, C_AMARILLO;

// ---------------------------------------------------------------------
//  Tiempo "de prueba": con el comando 'x' en el Monitor Serie cada minuto
//  dura 1 segundo para poder probar todo rapido.
// ---------------------------------------------------------------------
uint32_t SEG_POR_MIN = 60;
bool modoRapido = false;
time_t dosisForzada = 0;   // comando 'd': la dosis de hoy suena en 5 s

static inline long MIN(long m) { return m * (long)SEG_POR_MIN; }

// ---------------------------------------------------------------------
//  Memoria permanente
// ---------------------------------------------------------------------
Preferences prefs;

// Etapas de la dosis del dia (bits)
#define ET_RECORDATORIO 0x01
#define ET_ALERTA       0x02
#define ET_AVISO        0x04
#define ET_OMITIDA      0x08
#define ET_AYUNO_OK     0x10
#define ET_DESAYUNO     0x20

struct Dosis {
  int32_t dia;        // AAAAMMDD
  uint8_t estado;     // 0 pendiente, 1 tomada, 2 omitida
  uint8_t etapas;
  uint16_t libre;
  uint32_t tToma;     // epoch de la toma
};
Dosis dosis = {0, 0, 0, 0, 0};
time_t silenciadoHasta = 0;
time_t ultimaAlarma = 0;

int racha = 0;
int32_t rachaDia = 0;   // numero de dia de la ultima toma a tiempo
int simonRecord = 0;

// Estadisticas del dia (para el menu)
int32_t statsDia = 0;
int aguaHoy = 0, estirHoy = 0;
uint32_t segEscritorioHoy = 0;

// ---------------------------------------------------------------------
//  Escritorio
// ---------------------------------------------------------------------
enum AlertaEsc { AE_NINGUNA, AE_AGUA, AE_ESTIRAR, AE_PAUSA };
bool sesion = false;
time_t sesIni = 0, proxAgua = 0, proxEstirar = 0, alertaIni = 0, pausaFin = 0, ultimoBipEsc = 0;
AlertaEsc alertaEsc = AE_NINGUNA;
int ignoradasSeguidas = 0;
time_t ultimoSeg = 0;

// ---------------------------------------------------------------------
//  LEDs
// ---------------------------------------------------------------------
enum { L_ROJO, L_VERDE, L_NARANJA, L_AZUL, L_BLANCO, N_LEDS };
const uint8_t pinLed[N_LEDS] = {PIN_ROJO, PIN_VERDE, PIN_NARANJA, PIN_AZUL, PIN_BLANCO};
enum { LED_OFF, LED_ON, LED_LENTO, LED_RAPIDO };
uint8_t ledModo[N_LEDS] = {0};
bool ledsLibres = true;   // false mientras juega Simon

// ---------------------------------------------------------------------
//  Buzzer (activo) con patrones sin bloquear: {on, off, on, ..., 0}
// ---------------------------------------------------------------------
const uint16_t PAT_BIP[]       = {70, 0};
const uint16_t PAT_OK[]        = {50, 60, 120, 0};
const uint16_t PAT_ERROR[]     = {350, 0};
const uint16_t PAT_PASTILLA[]  = {180, 120, 180, 120, 180, 0};
const uint16_t PAT_ALARMA[]    = {400, 150, 400, 150, 400, 150, 400, 0};
const uint16_t PAT_AGUA[]      = {40, 90, 40, 0};
const uint16_t PAT_ESTIRAR[]   = {90, 140, 90, 0};
const uint16_t PAT_FIN_PAUSA[] = {90, 90, 90, 90, 300, 0};
const uint16_t *buzPat = nullptr;
uint8_t buzIdx = 0;
uint32_t buzT = 0;

void sonar(const uint16_t *pat) {
  buzPat = pat; buzIdx = 0; buzT = millis();
  digitalWrite(PIN_BUZZER, HIGH);
}
void callarBuzzer() { buzPat = nullptr; digitalWrite(PIN_BUZZER, LOW); }
void actualizarBuzzer() {
  if (!buzPat) return;
  if (millis() - buzT >= buzPat[buzIdx]) {
    buzIdx++; buzT = millis();
    if (buzPat[buzIdx] == 0) { callarBuzzer(); return; }
    digitalWrite(PIN_BUZZER, (buzIdx % 2 == 0) ? HIGH : LOW);
  }
}

// ---------------------------------------------------------------------
//  Botones (BTN1..BTN7)
// ---------------------------------------------------------------------
#define N_BTN 7
const uint8_t pinBtn[N_BTN] = {PIN_BTN1, PIN_BTN2, PIN_BTN3, PIN_BTN4, PIN_BTN5, PIN_BTN6, PIN_BTN7};
struct Boton { bool estable; bool ultimo; uint32_t tCambio; uint32_t tPresion; bool largoHecho; };
Boton btn[N_BTN];
bool corto[N_BTN], largo[N_BTN];
#define LARGO_MS 2000
enum { B1_MENU, B2_ESCRITORIO, B3_AGUA, B4_ESTIRAR, B5_SIMON, B6_DESAYUNO, B7_SILENCIO };

void leerBotones() {
  uint32_t ms = millis();
  for (int i = 0; i < N_BTN; i++) {
    corto[i] = largo[i] = false;
    bool l = digitalRead(pinBtn[i]) == LOW;          // true = presionado
    if (l != btn[i].ultimo) { btn[i].ultimo = l; btn[i].tCambio = ms; }
    if (ms - btn[i].tCambio > 30 && l != btn[i].estable) {
      btn[i].estable = l;
      if (l) { btn[i].tPresion = ms; btn[i].largoHecho = false; }
      else if (!btn[i].largoHecho) corto[i] = true;  // se solto antes de 2 s
    }
    if (btn[i].estable && !btn[i].largoHecho && ms - btn[i].tPresion >= LARGO_MS) {
      btn[i].largoHecho = true; largo[i] = true;
    }
  }
}

// ---------------------------------------------------------------------
//  Sensor Hall (tapa)
// ---------------------------------------------------------------------
bool tapaCerrada = true, tapaLeida = true;
uint32_t tHall = 0;
void alAbrirTapa();

void leerHall() {
  bool cerrada = digitalRead(PIN_HALL) == HALL_NIVEL_CERRADA;
  if (cerrada != tapaLeida) { tapaLeida = cerrada; tHall = millis(); }
  if (millis() - tHall > 300 && cerrada != tapaCerrada) {
    tapaCerrada = cerrada;
    Serial.printf("[tapa] %s (nivel DO=%s)\n", cerrada ? "CERRADA" : "ABIERTA",
                  digitalRead(PIN_HALL) ? "HIGH" : "LOW");
    if (!cerrada) alAbrirTapa();
  }
}

// ---------------------------------------------------------------------
//  Hora
// ---------------------------------------------------------------------
bool horaOK = false;
bool finDeSemana(const tm &t) { return t.tm_wday == 0 || t.tm_wday == 6; }
int32_t claveDia(const tm &t) { return (t.tm_year + 1900) * 10000L + (t.tm_mon + 1) * 100 + t.tm_mday; }
time_t aHoy(const tm &t, int h, int m) { tm x = t; x.tm_hour = h; x.tm_min = m; x.tm_sec = 0; return mktime(&x); }
int32_t numeroDia(const tm &t) { tm x = t; x.tm_hour = 12; x.tm_min = 0; x.tm_sec = 0; return (int32_t)(mktime(&x) / 86400); }
const char *DIAS[] = {"Dom", "Lun", "Mar", "Mie", "Jue", "Vie", "Sab"};

time_t horaDosis(const tm &t) {
  if (dosisForzada) return dosisForzada;
  return finDeSemana(t) ? aHoy(t, DOSIS_FS_HORA, DOSIS_FS_MIN) : aHoy(t, DOSIS_LV_HORA, DOSIS_LV_MIN);
}
bool enVentana(const tm &t) {
  if (modoRapido) return true;
  time_t now = mktime((tm *)&t);
  time_t ini = finDeSemana(t) ? aHoy(t, DOSIS_FS_HORA, DOSIS_FS_MIN) : aHoy(t, VENTANA_LV_HORA, VENTANA_LV_MIN);
  return now >= ini && t.tm_hour < VENTANA_FIN_HORA;
}

// ---------------------------------------------------------------------
//  Cola de eventos (LittleFS) y envio a Google
// ---------------------------------------------------------------------
const char *COLA = "/cola.txt";
int colaCount = 0;
bool fsOK = false;
String estadoGoogle = "sin probar";

void contarCola() {
  colaCount = 0;
  File f = LittleFS.open(COLA, "r");
  if (!f) return;
  while (f.available()) { if (f.read() == '\n') colaCount++; }
  f.close();
}

void registrar(const char *tipo, const String &detalle = "", long retraso = 0, long valor = 0) {
  time_t now = time(nullptr);
  long ts = (now > 1700000000) ? (long)now : 0;
  String linea = String("{\"ts\":") + ts + ",\"tipo\":\"" + tipo + "\",\"detalle\":\"" + detalle +
                 "\",\"retraso\":" + retraso + ",\"valor\":" + valor +
                 ",\"temp\":" + String(temperatureRead(), 1) +
                 ",\"prueba\":" + (modoRapido || dosisForzada ? 1 : 0) + "}";
  Serial.println("[evento] " + linea);
  if (!fsOK) return;
  File f = LittleFS.open(COLA, "a");
  if (!f) return;
  if (f.size() < 200000) { f.println(linea); colaCount++; }
  f.close();
}

bool enviarCola() {
  if (WiFi.status() != WL_CONNECTED || colaCount == 0 || !fsOK) return false;
  const int MAXL = 15;
  String lineas[MAXL];
  int n = 0;
  File f = LittleFS.open(COLA, "r");
  if (!f) return false;
  while (f.available() && n < MAXL) {
    String l = f.readStringUntil('\n'); l.trim();
    if (l.length()) lineas[n++] = l;
  }
  f.close();
  if (n == 0) { LittleFS.remove(COLA); colaCount = 0; return false; }

  String cuerpo = String("{\"token\":\"") + TOKEN + "\",\"dispositivo\":\"pastillero\",\"eventos\":[";
  for (int i = 0; i < n; i++) { if (i) cuerpo += ","; cuerpo += lineas[i]; }
  cuerpo += "]}";

  WiFiClientSecure cli; cli.setInsecure();
  HTTPClient http;
  http.setTimeout(12000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);  // Google responde 302 = recibido
  if (!http.begin(cli, URL_SCRIPT)) return false;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(cuerpo);
  http.end();
  Serial.printf("[google] envio %d eventos -> HTTP %d\n", n, code);
  if (code != 200 && code != 302) { estadoGoogle = "error " + String(code); return false; }

  // Quitar de la cola las lineas enviadas
  File in = LittleFS.open(COLA, "r");
  File out = LittleFS.open("/cola.tmp", "w");
  int saltadas = 0;
  while (in && in.available()) {
    String l = in.readStringUntil('\n');
    String lt = l; lt.trim();
    if (!lt.length()) continue;
    if (saltadas < n) { saltadas++; continue; }
    out.println(lt);
  }
  if (in) in.close();
  out.close();
  LittleFS.remove(COLA);
  LittleFS.rename("/cola.tmp", COLA);
  contarCola();
  return true;
}

// Comprueba URL y TOKEN con un GET (?accion=ping)
void probarGoogle() {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClientSecure cli; cli.setInsecure();
  HTTPClient http;
  http.setTimeout(12000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  String url = String(URL_SCRIPT) + "?accion=ping&token=" + TOKEN;
  if (!http.begin(cli, url)) { estadoGoogle = "URL mala"; return; }
  int code = http.GET();
  String r = (code > 0) ? http.getString() : "";
  http.end();
  if (code == 200 && r.indexOf("\"ok\":true") >= 0) estadoGoogle = "OK";
  else if (r.indexOf("token") >= 0) estadoGoogle = "TOKEN malo";
  else estadoGoogle = "error " + String(code);
  Serial.printf("[google] ping -> %d  %s\n", code, estadoGoogle.c_str());
}

// ---------------------------------------------------------------------
//  Pantalla: estado, mensajes temporales y menu
// ---------------------------------------------------------------------
enum Expr { E_NORMAL, E_DORMIDO, E_FELIZ, E_TRISTE, E_ALARMA, E_SORPRESA, E_CANSADO };
enum Icono { I_NADA, I_PASTILLA, I_GOTA, I_ESTIRAR, I_DESAYUNO, I_RELOJ, I_CAMPANA, I_CHECK, I_MONITOR, I_LLAMA, I_ALERTA };

struct Mensaje { String l1; String l2; Icono ico; Expr expr; uint32_t hasta; };
Mensaje msg = {"", "", I_NADA, E_NORMAL, 0};
void mostrar(const String &l1, const String &l2, Icono ico, Expr e, uint32_t ms = 3000) {
  msg.l1 = l1; msg.l2 = l2; msg.ico = ico; msg.expr = e; msg.hasta = millis() + ms;
}

int menuPagina = 0;            // 0 = ojos, 1..4 = pantallas del menu
uint32_t menuHasta = 0;
uint32_t despiertoHasta = 0;   // los ojos se despiertan un rato al tocar un boton
bool dormidoAhora = false;

// Animacion de los ojos
uint32_t frame = 0;
uint32_t tParpadeo = 0, finParpadeo = 0, tMirada = 0;
float miraX = 0, miraY = 0, objX = 0, objY = 0;

void miraHacia(int boton) {
  // BTN1 a la izquierda; fila de arriba BTN2-4, fila de abajo BTN5-7
  static const int8_t mx[N_BTN] = {-6, -3, 0, 4, -3, 0, 4};
  static const int8_t my[N_BTN] = {0, -4, -4, -4, 4, 4, 4};
  objX = mx[boton]; objY = my[boton]; tMirada = millis() + 1500;
}

void ojo(int x, int y, int w, int h, Expr e, uint16_t c, bool izq) {
  int cx = x + w / 2, cy = y + h / 2;
  switch (e) {
    case E_DORMIDO:
      lienzo.fillRoundRect(x, cy - 2, w, 5, 2, c);
      break;
    case E_CANSADO:
      lienzo.fillRoundRect(x, y, w, h, 8, c);
      lienzo.fillRect(x - 1, y - 1, w + 2, h / 2 + 1, NEGRO);
      break;
    case E_FELIZ:
      lienzo.fillRoundRect(x, y, w, h, 8, c);
      lienzo.fillCircle(cx, y + h + h / 5, w * 3 / 4, NEGRO);
      break;
    case E_TRISTE:
      lienzo.fillRoundRect(x, y + 4, w, h - 4, 8, c);
      if (izq) lienzo.fillTriangle(x - 1, y - 1, x + w + 1, y - 1, x - 1, y + h / 2, NEGRO);
      else     lienzo.fillTriangle(x - 1, y - 1, x + w + 1, y - 1, x + w + 1, y + h / 2, NEGRO);
      break;
    case E_ALARMA:
      lienzo.fillCircle(cx, cy, w / 2 + 2, c);
      lienzo.fillCircle(cx, cy, w / 2 - 6, NEGRO);
      lienzo.fillCircle(cx, cy, 4, c);
      break;
    case E_SORPRESA:
      lienzo.fillCircle(cx, cy, w / 2 + 1, c);
      lienzo.fillCircle(cx, cy, w / 2 - 5, NEGRO);
      break;
    default:
      lienzo.fillRoundRect(x, y, w, h, 8, c);
  }
}

// Dibuja los dos ojos dentro del area [x0, x0+aw)
void dibujarOjos(int x0, int aw, Expr e, uint16_t c, bool conTexto) {
  uint32_t ms = millis();
  int w = aw >= 140 ? 34 : 26, h = aw >= 140 ? 40 : 32, gap = aw >= 140 ? 24 : 14;
  int alto = conTexto ? 66 : 80;
  int left = x0 + (aw - (2 * w + gap)) / 2;
  int y = (alto - h) / 2;

  // Parpadeo y mirada solo con ojos abiertos
  bool parpadea = false;
  if (e == E_NORMAL || e == E_ALARMA || e == E_SORPRESA) {
    if (ms > tParpadeo) { finParpadeo = ms + 130; tParpadeo = ms + random(2500, 5500); }
    parpadea = ms < finParpadeo;
    if (ms > tMirada) { objX = random(-6, 7); objY = random(-3, 4); tMirada = ms + random(1500, 4000); }
  } else { objX = 0; objY = 0; }
  miraX += (objX - miraX) * 0.25f; miraY += (objY - miraY) * 0.25f;
  int dx = (int)miraX, dy = (int)miraY;

  Expr ee = parpadea ? E_DORMIDO : e;
  ojo(left + dx, y + dy, w, h, ee, c, true);
  ojo(left + w + gap + dx, y + dy, w, h, ee, c, false);

  if (e == E_DORMIDO) {            // "z Z" flotando
    int f = (frame / 6) % 20;
    lienzo.setTextColor(C_GRIS); lienzo.setTextSize(1);
    lienzo.setCursor(x0 + aw - 22, 18 - f / 3); lienzo.print("z");
    lienzo.setTextSize(2);
    lienzo.setCursor(x0 + aw - 14, 8 - f / 4); lienzo.print("Z");
    lienzo.setTextSize(1);
  }
}

void lineaGruesa(int x0, int y0, int x1, int y1, uint16_t c) {
  for (int d = -1; d <= 1; d++) { lienzo.drawLine(x0 + d, y0, x1 + d, y1, c); lienzo.drawLine(x0, y0 + d, x1, y1 + d, c); }
}

// Figuras de 50x60 aprox centradas en (cx, cy). p = progreso 0..1
void dibujarIcono(Icono ico, int cx, int cy, float p) {
  int f = frame;
  switch (ico) {
    case I_PASTILLA: {
      int b = ((f / 5) % 2) ? 1 : 0;   // pequeno salto
      lienzo.fillRoundRect(cx - 22, cy - 9 - b, 44, 18, 9, C_ROJO);
      lienzo.fillRoundRect(cx, cy - 9 - b, 22, 18, 9, BLANCO);
      lienzo.fillRect(cx, cy - 9 - b, 6, 18, BLANCO);
      lienzo.drawRoundRect(cx - 22, cy - 9 - b, 44, 18, 9, C_GRIS);
      lienzo.drawFastHLine(cx - 16, cy - 4 - b, 10, rgb(255, 150, 150));
      break;
    }
    case I_GOTA: {
      int r = 13;
      lienzo.fillTriangle(cx - r + 1, cy + 2, cx + r - 1, cy + 2, cx, cy - 22, C_AGUA);
      lienzo.fillCircle(cx, cy + 6, r, C_AGUA);
      if (p > 0) {   // se "llena" de blanco al confirmar
        int alto = (int)(p * 34);
        lienzo.fillRect(cx - r, cy + 19 - alto, 2 * r, 2, BLANCO);
      }
      lienzo.fillCircle(cx - 5, cy + 4, 3, BLANCO);
      break;
    }
    case I_ESTIRAR: {
      int a = ((f / 8) % 2) ? 4 : -2;   // brazos se mueven
      lienzo.fillCircle(cx, cy - 18, 6, C_AMARILLO);
      lineaGruesa(cx, cy - 12, cx, cy + 8, C_AMARILLO);
      lineaGruesa(cx, cy - 8, cx - 12, cy - 26 - a, C_AMARILLO);
      lineaGruesa(cx, cy - 8, cx + 12, cy - 26 - a, C_AMARILLO);
      lineaGruesa(cx, cy + 8, cx - 9, cy + 24, C_AMARILLO);
      lineaGruesa(cx, cy + 8, cx + 9, cy + 24, C_AMARILLO);
      break;
    }
    case I_DESAYUNO: {
      lienzo.fillRoundRect(cx - 24, cy + 14, 48, 6, 3, C_GRIS);          // plato
      lienzo.fillRoundRect(cx - 14, cy - 6, 24, 20, 4, BLANCO);          // taza
      lienzo.drawCircle(cx + 12, cy + 3, 6, BLANCO);
      lienzo.drawCircle(cx + 12, cy + 3, 5, BLANCO);
      lienzo.fillRect(cx - 12, cy - 4, 20, 4, C_CAFE);
      int s = (f / 6) % 3;                                                 // vapor
      for (int i = 0; i < 2; i++) {
        int x = cx - 7 + i * 9;
        lienzo.drawLine(x, cy - 10 - s, x + 3, cy - 16 - s, C_GRIS);
        lienzo.drawLine(x + 3, cy - 16 - s, x, cy - 22 - s, C_GRIS);
      }
      break;
    }
    case I_RELOJ: {
      int h = 22;
      lienzo.drawFastHLine(cx - 14, cy - h - 2, 28, C_NARANJA);
      lienzo.drawFastHLine(cx - 14, cy + h + 2, 28, C_NARANJA);
      lienzo.drawTriangle(cx - 12, cy - h, cx + 12, cy - h, cx, cy, C_NARANJA);
      lienzo.drawTriangle(cx - 12, cy + h, cx + 12, cy + h, cx, cy, C_NARANJA);
      float q = constrain(p, 0.0f, 1.0f);
      int arriba = (int)((1 - q) * (h - 2));                               // arena que queda arriba
      if (arriba > 1) lienzo.fillTriangle(cx - arriba / 2, cy - arriba, cx + arriba / 2, cy - arriba, cx, cy - 1, C_AMARILLO);
      int abajo = (int)(q * (h - 2));
      if (abajo > 1) lienzo.fillTriangle(cx - abajo / 2 - 1, cy + h - 1, cx + abajo / 2 + 1, cy + h - 1, cx, cy + h - abajo, C_AMARILLO);
      if ((f / 4) % 2) lienzo.drawFastVLine(cx, cy, h - abajo, C_AMARILLO);
      break;
    }
    case I_CAMPANA: {
      lienzo.fillCircle(cx, cy - 6, 12, C_AMARILLO);
      lienzo.fillRect(cx - 12, cy - 6, 25, 14, C_AMARILLO);
      lienzo.fillRoundRect(cx - 17, cy + 6, 35, 5, 2, C_AMARILLO);
      lienzo.fillCircle(cx, cy + 14, 4, C_AMARILLO);
      lineaGruesa(cx - 18, cy - 20, cx + 18, cy + 18, C_ROJO);
      break;
    }
    case I_CHECK:
      lineaGruesa(cx - 16, cy, cx - 5, cy + 12, C_VERDE);
      lineaGruesa(cx - 5, cy + 12, cx + 18, cy - 14, C_VERDE);
      break;
    case I_MONITOR:
      lienzo.drawRoundRect(cx - 22, cy - 18, 44, 28, 3, C_AZUL);
      lienzo.fillRect(cx - 19, cy - 15, 38, 22, rgb(20, 40, 90));
      lienzo.fillRect(cx - 3, cy + 10, 6, 6, C_AZUL);
      lienzo.fillRect(cx - 12, cy + 16, 24, 3, C_AZUL);
      break;
    case I_LLAMA: {
      int b = (f / 4) % 2;
      lienzo.fillCircle(cx, cy + 8, 13, C_NARANJA);
      lienzo.fillTriangle(cx - 13, cy + 6, cx + 13, cy + 6, cx + b * 2, cy - 22, C_NARANJA);
      lienzo.fillCircle(cx, cy + 11, 7, C_AMARILLO);
      lienzo.fillTriangle(cx - 7, cy + 10, cx + 7, cy + 10, cx - b, cy - 4, C_AMARILLO);
      break;
    }
    case I_ALERTA:
      lienzo.fillTriangle(cx, cy - 20, cx - 20, cy + 16, cx + 20, cy + 16, C_AMARILLO);
      lienzo.fillRect(cx - 2, cy - 8, 5, 14, NEGRO);
      lienzo.fillRect(cx - 2, cy + 9, 5, 4, NEGRO);
      break;
    default: break;
  }
}

void textoCentro(const String &s, int y, uint16_t c, int x0 = 0, int w = 160, int tam = 1) {
  lienzo.setTextSize(tam);
  lienzo.setTextColor(c);
  int ancho = s.length() * 6 * tam;
  lienzo.setCursor(x0 + (w - ancho) / 2, y);
  lienzo.print(s);
  lienzo.setTextSize(1);
}

String mmss(long seg) {
  if (seg < 0) seg = 0;
  char b[12]; snprintf(b, sizeof(b), "%ld:%02ld", seg / 60, seg % 60); return String(b);
}
String hhmm(time_t t) {
  tm x; localtime_r(&t, &x); char b[8]; snprintf(b, sizeof(b), "%d:%02d", x.tm_hour, x.tm_min); return String(b);
}
String duracion(long seg) {
  char b[16]; snprintf(b, sizeof(b), "%ldh %02ldm", seg / 3600, (seg % 3600) / 60); return String(b);
}

// Escena con ojos a la izquierda y figura a la derecha
void escena(Expr e, uint16_t colOjo, Icono ico, float p, const String &l1, const String &l2 = "") {
  bool texto = l1.length() > 0;
  dibujarOjos(0, 100, e, colOjo, texto);
  dibujarIcono(ico, 130, texto ? 30 : 38, p);
  if (texto) textoCentro(l1, 70, BLANCO, 0, 160);
  if (l2.length()) textoCentro(l2, 58, C_AMARILLO, 100, 60);
}

void pantallaMenu(time_t now) {
  lienzo.setTextSize(1);
  tm t; localtime_r(&now, &t);
  switch (menuPagina) {
    case 1: {
      textoCentro("HOY  (1/4)", 2, C_AMARILLO);
      lienzo.setTextColor(BLANCO);
      lienzo.setCursor(4, 18);
      if (!horaOK) lienzo.print("Pastilla: sin hora");
      else if (dosis.estado == 1) lienzo.print("Pastilla: OK " + hhmm(dosis.tToma));
      else if (dosis.estado == 2) lienzo.print("Pastilla: OMITIDA");
      else lienzo.print("Pastilla: pendiente " + hhmm(horaDosis(t)));
      lienzo.setCursor(4, 32);
      if (dosis.estado == 1) {
        long falta = (long)dosis.tToma + MIN(AYUNO_MIN) - (long)now;
        lienzo.print(falta > 0 ? "Ayuno: faltan " + mmss(falta) : String("Ayuno: listo"));
      } else lienzo.print("Ayuno: -");
      lienzo.setCursor(4, 46);
      lienzo.print((dosis.etapas & ET_DESAYUNO) ? "Desayuno: registrado" : "Desayuno: -");
      lienzo.setCursor(4, 62); lienzo.setTextColor(C_GRIS);
      lienzo.print(horaOK ? String(DIAS[t.tm_wday]) + " " + hhmm(now) : String("--:--"));
      break;
    }
    case 2: {
      textoCentro("ESCRITORIO  (2/4)", 2, C_AMARILLO);
      lienzo.setTextColor(BLANCO);
      lienzo.setCursor(4, 18);
      lienzo.print(sesion ? "Sesion: " + duracion(now - sesIni) : String("Sesion: inactiva"));
      lienzo.setCursor(4, 32); lienzo.print("Hoy: " + duracion(segEscritorioHoy));
      lienzo.setCursor(4, 46); lienzo.print("Agua: " + String(aguaHoy) + " vasos");
      lienzo.setCursor(4, 60); lienzo.print("Estiramientos: " + String(estirHoy));
      break;
    }
    case 3: {
      textoCentro("RACHA  (3/4)", 2, C_AMARILLO);
      dibujarIcono(I_LLAMA, 35, 45, 0);
      lienzo.setTextColor(BLANCO); lienzo.setTextSize(3);
      lienzo.setCursor(70, 30); lienzo.print(racha);
      lienzo.setTextSize(1); lienzo.setCursor(70, 60);
      lienzo.print(racha == 1 ? "dia a tiempo" : "dias a tiempo");
      break;
    }
    case 4: {
      textoCentro("CONEXION  (4/4)", 2, C_AMARILLO);
      lienzo.setTextColor(BLANCO);
      lienzo.setCursor(4, 16);
      if (WiFi.status() == WL_CONNECTED) lienzo.print("WiFi: OK " + String(WiFi.RSSI()) + " dBm");
      else lienzo.print("WiFi: sin conexion");
      lienzo.setCursor(4, 28); lienzo.print("Google: " + estadoGoogle);
      lienzo.setCursor(4, 40); lienzo.print("Pendientes: " + String(colaCount));
      lienzo.setCursor(4, 52); lienzo.print(horaOK ? "Hora: " + hhmm(now) + " " + DIAS[t.tm_wday] : String("Hora: sin sincronizar"));
      lienzo.setCursor(4, 64); lienzo.print(String("Tapa: ") + (tapaCerrada ? "cerrada" : "abierta") + (modoRapido ? "  [RAPIDO]" : ""));
      break;
    }
  }
}

// Decide que mostrar segun la prioridad y apaga todo si duerme
void dibujar(time_t now) {
  frame++;
  lienzo.fillScreen(NEGRO);
  dormidoAhora = false;
  uint32_t ms = millis();
  tm t; localtime_r(&now, &t);
  time_t T = horaOK ? horaDosis(t) : 0;

  if (ms < msg.hasta) {
    escena(msg.expr, msg.expr == E_TRISTE ? C_GRIS : C_OJO, msg.ico, 1.0f, msg.l1, msg.l2);
  } else if (menuPagina > 0) {
    pantallaMenu(now);
  } else if (!horaOK) {
    dibujarOjos(0, 160, E_CANSADO, C_OJO, true);
    textoCentro(WiFi.status() == WL_CONNECTED ? "Sincronizando hora..." : "Sin WiFi: sin hora", 70, C_AMARILLO);
  } else if (dosis.estado == 0 && now >= T) {
    bool alarma = (dosis.etapas & ET_ALERTA) && now >= silenciadoHasta;
    escena(alarma ? E_ALARMA : E_SORPRESA, alarma ? C_ALERTA : C_OJO, I_PASTILLA, 0, "Toma tu pastilla!", mmss(now - T));
  } else if (sesion && alertaEsc == AE_PAUSA) {
    escena(E_FELIZ, C_OJO, I_ESTIRAR, 0, "Pausa: estirate", mmss(pausaFin - now));
  } else if (sesion && alertaEsc == AE_ESTIRAR) {
    escena(E_SORPRESA, C_OJO, I_ESTIRAR, 0, "Hora de estirarte!");
  } else if (sesion && alertaEsc == AE_AGUA) {
    escena(E_SORPRESA, C_OJO, I_GOTA, 0, "Toma agua!");
  } else if (dosis.estado == 1 && now < (time_t)dosis.tToma + MIN(AYUNO_MIN)) {
    long falta = (long)dosis.tToma + MIN(AYUNO_MIN) - (long)now;
    float p = 1.0f - (float)falta / (float)MIN(AYUNO_MIN);
    escena(E_NORMAL, C_OJO, I_RELOJ, p, "Ayuno: " + mmss(falta));
  } else if (dosis.estado == 1 && (dosis.etapas & ET_AYUNO_OK) && !(dosis.etapas & ET_DESAYUNO) &&
             now < (time_t)dosis.tToma + MIN(VERDE_HORAS * 60L)) {
    escena(E_FELIZ, C_OJO, I_DESAYUNO, 0, "A desayunar! (BTN6)");
  } else if (sesion || ms < despiertoHasta) {
    dibujarOjos(0, 160, E_NORMAL, C_OJO, false);
  } else {
    dormidoAhora = true;                       // dormido: solo los ojos, todo apagado
    dibujarOjos(0, 160, E_DORMIDO, C_GRIS, false);
  }
  tft.drawRGBBitmap(0, 0, lienzo.getBuffer(), 160, 80);
}

// ---------------------------------------------------------------------
//  LEDs segun el estado
// ---------------------------------------------------------------------
void calcularLeds(time_t now) {
  for (int i = 0; i < N_LEDS; i++) ledModo[i] = LED_OFF;
  if (!horaOK) return;
  tm t; localtime_r(&now, &t);
  time_t T = horaDosis(t);
  if (dosis.estado == 0 && now >= T)
    ledModo[L_ROJO] = ((dosis.etapas & ET_ALERTA) && now >= silenciadoHasta) ? LED_RAPIDO : LED_LENTO;
  if (dosis.estado == 1 && now < (time_t)dosis.tToma + MIN(AYUNO_MIN)) ledModo[L_NARANJA] = LED_ON;
  if (dosis.estado == 1 && (dosis.etapas & ET_AYUNO_OK) && !(dosis.etapas & ET_DESAYUNO) &&
      now < (time_t)dosis.tToma + MIN(VERDE_HORAS * 60L)) ledModo[L_VERDE] = LED_ON;
  if (sesion) ledModo[L_AZUL] = LED_ON;
  if (sesion && alertaEsc == AE_ESTIRAR) ledModo[L_BLANCO] = LED_LENTO;
  if (sesion && alertaEsc == AE_PAUSA) ledModo[L_BLANCO] = LED_ON;
  if (sesion && alertaEsc == AE_AGUA) ledModo[L_AZUL] = LED_LENTO;
  if (dormidoAhora) for (int i = 0; i < N_LEDS; i++) ledModo[i] = LED_OFF;
}

void actualizarLeds() {
  if (!ledsLibres) return;
  uint32_t ms = millis();
  for (int i = 0; i < N_LEDS; i++) {
    bool on = false;
    switch (ledModo[i]) {
      case LED_ON: on = true; break;
      case LED_LENTO: on = (ms / 500) % 2; break;
      case LED_RAPIDO: on = (ms / 150) % 2; break;
    }
    digitalWrite(pinLed[i], on ? HIGH : LOW);
  }
}

// ---------------------------------------------------------------------
//  Logica de la pastilla
// ---------------------------------------------------------------------
void guardarDosis() { prefs.putBytes("dosis", &dosis, sizeof(dosis)); }

void nuevoDia(const tm &t) {
  int32_t hoy = claveDia(t);
  if (dosis.dia != hoy) {
    dosis = {hoy, 0, 0, 0, 0};
    silenciadoHasta = 0;
    dosisForzada = 0;
    guardarDosis();
    Serial.printf("[dia] nuevo dia %ld, dosis a las %s\n", (long)hoy, hhmm(horaDosis(t)).c_str());
  }
  if (statsDia != hoy) { statsDia = hoy; aguaHoy = estirHoy = 0; segEscritorioHoy = 0; }
}

void actualizarDosis(time_t now, const tm &t) {
  time_t T = horaDosis(t);
  if (dosis.estado == 0) {
    if (now >= T && !(dosis.etapas & ET_RECORDATORIO)) {
      dosis.etapas |= ET_RECORDATORIO; guardarDosis();
      registrar("recordatorio", "", 0, 0);
      sonar(PAT_PASTILLA);
    }
    if (now >= T + MIN(ALERTA_SONORA_MIN) && !(dosis.etapas & ET_ALERTA)) {
      dosis.etapas |= ET_ALERTA; guardarDosis();
      registrar("alerta_sonora", "", ALERTA_SONORA_MIN, 0);
    }
    if ((dosis.etapas & ET_ALERTA) && now >= silenciadoHasta && now - ultimaAlarma >= 20) {
      ultimaAlarma = now; sonar(PAT_ALARMA);
    }
    if (now >= T + MIN(AVISO_MIN) && !(dosis.etapas & ET_AVISO)) {
      dosis.etapas |= ET_AVISO; guardarDosis();
      registrar("aviso_familiar", "sin toma", AVISO_MIN, 0);
    }
    if (now >= T + MIN(OMITIDA_MIN) && !(dosis.etapas & ET_OMITIDA)) {
      dosis.etapas |= ET_OMITIDA; dosis.estado = 2; guardarDosis();
      registrar("omitida", "", OMITIDA_MIN, 0);
      racha = 0; prefs.putInt("racha", racha);
      callarBuzzer();
      mostrar("Dosis omitida", "", I_PASTILLA, E_TRISTE, 6000);
    }
  } else if (dosis.estado == 1) {
    if (now >= (time_t)dosis.tToma + MIN(AYUNO_MIN) && !(dosis.etapas & ET_AYUNO_OK)) {
      dosis.etapas |= ET_AYUNO_OK; guardarDosis();
      registrar("ayuno_completo", "", 0, AYUNO_MIN);
      sonar(PAT_OK);
    }
  }
}

void alAbrirTapa() {
  despiertoHasta = millis() + 15000;
  time_t now = time(nullptr);
  if (!horaOK) { registrar("apertura", "sin hora"); return; }
  tm t; localtime_r(&now, &t);
  nuevoDia(t);
  time_t T = horaDosis(t);
  long retraso = (long)(now - T) / 60;
  if (modoRapido) retraso = (long)(now - T) / (long)SEG_POR_MIN;

  if (dosis.estado == 1) {
    if (now - (time_t)dosis.tToma < (time_t)EXTRA_HORAS * 3600) {
      registrar("apertura_extra", "posible doble dosis", retraso, (now - dosis.tToma) / 60);
      sonar(PAT_ERROR);
      mostrar("Ya la tomaste hoy!", hhmm(dosis.tToma), I_ALERTA, E_SORPRESA, 5000);
    } else {
      registrar("apertura", "despues de la toma");
    }
    return;
  }
  if (now < T - MIN(ANTICIPO_MIN)) {
    registrar("apertura", "fuera de horario");
    mostrar("Aun no es la hora", hhmm(T), I_RELOJ, E_NORMAL, 3000);
    return;
  }
  bool tarde = dosis.estado == 2;
  dosis.estado = 1;
  dosis.tToma = (uint32_t)now;
  guardarDosis();
  callarBuzzer();
  registrar("toma", tarde ? "tarde (ya estaba omitida)" : (retraso < 0 ? "anticipada" : "a tiempo"), retraso, 0);

  // Racha: dias seguidos tomandola a tiempo (antes del aviso)
  if (!tarde && retraso <= AVISO_MIN) {
    int32_t d = numeroDia(t);
    if (rachaDia == d - 1) racha++; else if (rachaDia != d) racha = 1;
    rachaDia = d;
    prefs.putInt("racha", racha); prefs.putInt("rachaDia", rachaDia);
  }
  sonar(PAT_OK);
  mostrar("Toma registrada!", hhmm(now), I_CHECK, E_FELIZ, 4000);
}

// ---------------------------------------------------------------------
//  Logica del escritorio
// ---------------------------------------------------------------------
void iniciarSesion(time_t now) {
  sesion = true; sesIni = now;
  proxAgua = now + MIN(AGUA_CADA_MIN);
  proxEstirar = now + MIN(ESTIRAR_CADA_MIN);
  alertaEsc = AE_NINGUNA; ignoradasSeguidas = 0;
  registrar("sesion_inicio");
  sonar(PAT_OK);
  mostrar("Hola! Sesion iniciada", "", I_MONITOR, E_FELIZ, 3000);
}

void terminarSesion(time_t now, const char *motivo) {
  if (!sesion) return;
  long minutos = (long)(now - sesIni) / 60;
  registrar(strcmp(motivo, "olvidada") == 0 ? "sesion_olvidada" : "sesion_fin", motivo, 0, minutos);
  sesion = false; alertaEsc = AE_NINGUNA;
  sonar(PAT_BIP);
  mostrar("Sesion terminada", duracion(now - sesIni), I_MONITOR, E_CANSADO, 3500);
  despiertoHasta = millis() + 4000;
}

void actualizarEscritorio(time_t now, const tm &t) {
  if (!sesion) return;
  if (now != ultimoSeg) { if (ultimoSeg) segEscritorioHoy += (uint32_t)(now - ultimoSeg); ultimoSeg = now; }
  if (!modoRapido && t.tm_hour >= VENTANA_FIN_HORA && now - sesIni > 60) { terminarSesion(now, "22h"); return; }

  if (alertaEsc == AE_PAUSA) {
    if (now >= pausaFin) {
      registrar("pausa_fin", "completa", 0, PAUSA_MIN);
      estirHoy++;
      alertaEsc = AE_NINGUNA;
      proxEstirar = now + MIN(ESTIRAR_CADA_MIN);
      sonar(PAT_FIN_PAUSA);
      mostrar("Bien hecho!", "", I_CHECK, E_FELIZ, 3000);
    }
    return;
  }

  if (alertaEsc == AE_AGUA || alertaEsc == AE_ESTIRAR) {
    bool agua = alertaEsc == AE_AGUA;
    if (now - alertaIni >= MIN(RESPONDER_MIN)) {
      registrar(agua ? "agua_ignorada" : "estirar_ignorada", "", RESPONDER_MIN, 0);
      if (agua) proxAgua = now + MIN(REPETIR_MIN); else proxEstirar = now + MIN(REPETIR_MIN);
      alertaEsc = AE_NINGUNA;
      if (++ignoradasSeguidas >= IGNORADAS_CIERRE) terminarSesion(now, "olvidada");
    } else if (now - ultimoBipEsc >= 90) {
      ultimoBipEsc = now; sonar(agua ? PAT_AGUA : PAT_ESTIRAR);
    }
    return;
  }

  if (!enVentana(t)) return;
  // la pastilla tiene prioridad: no lanzar alertas de escritorio mientras suena
  if (dosis.estado == 0 && now >= horaDosis(t)) return;

  if (now >= proxEstirar) {
    alertaEsc = AE_ESTIRAR; alertaIni = now; ultimoBipEsc = now;
    registrar("estirar_alerta"); sonar(PAT_ESTIRAR);
  } else if (now >= proxAgua) {
    alertaEsc = AE_AGUA; alertaIni = now; ultimoBipEsc = now;
    registrar("agua_alerta"); sonar(PAT_AGUA);
  }
}

// ---------------------------------------------------------------------
//  Juego Simon (BTN2 rojo, BTN3 azul, BTN5 verde, BTN6 blanco)
// ---------------------------------------------------------------------
const uint8_t simonBtn[4] = {B2_ESCRITORIO, B3_AGUA, B5_SIMON, B6_DESAYUNO};
const uint8_t simonLed[4] = {L_ROJO, L_AZUL, L_VERDE, L_BLANCO};

void simonPantalla(int activo, int puntos, const char *txt) {
  lienzo.fillScreen(NEGRO);
  uint16_t cols[4] = {C_ROJO, C_AZUL, C_VERDE, BLANCO};
  for (int i = 0; i < 4; i++) {
    int x = 6 + (i % 2) * 34, y = 6 + (i / 2) * 34;
    if (i == activo) lienzo.fillRoundRect(x, y, 30, 30, 6, cols[i]);
    else lienzo.drawRoundRect(x, y, 30, 30, 6, cols[i]);
  }
  textoCentro("SIMON", 6, C_AMARILLO, 76, 84, 2);
  textoCentro("Puntos " + String(puntos), 30, BLANCO, 76, 84);
  textoCentro("Record " + String(simonRecord), 44, C_GRIS, 76, 84);
  textoCentro(txt, 62, C_AMARILLO, 76, 84);
  tft.drawRGBBitmap(0, 0, lienzo.getBuffer(), 160, 80);
}

bool simonDebeSalir() {
  time_t now = time(nullptr);
  if (!horaOK) return false;
  tm t; localtime_r(&now, &t);
  return dosis.estado == 0 && now >= horaDosis(t);   // llego la hora de la pastilla
}

void simonEncender(int i, int ms, int puntos) {
  digitalWrite(pinLed[simonLed[i]], HIGH);
  digitalWrite(PIN_BUZZER, HIGH);
  simonPantalla(i, puntos, "");
  delay(60);
  digitalWrite(PIN_BUZZER, LOW);
  delay(ms - 60);
  digitalWrite(pinLed[simonLed[i]], LOW);
  simonPantalla(-1, puntos, "");
}

// Espera una tecla del juego. -1 = tiempo agotado, -2 = salir (BTN1/BTN7)
int simonLeer(uint32_t limiteMs, int puntos) {
  uint32_t t0 = millis();
  while (millis() - t0 < limiteMs) {
    if (digitalRead(PIN_BTN1) == LOW || digitalRead(PIN_BTN7) == LOW) { delay(300); return -2; }
    for (int i = 0; i < 4; i++) {
      if (digitalRead(pinBtn[simonBtn[i]]) == LOW) {
        delay(25);
        if (digitalRead(pinBtn[simonBtn[i]]) == LOW) {
          digitalWrite(pinLed[simonLed[i]], HIGH);
          simonPantalla(i, puntos, "");
          while (digitalRead(pinBtn[simonBtn[i]]) == LOW) delay(5);
          digitalWrite(pinLed[simonLed[i]], LOW);
          delay(40);
          return i;
        }
      }
    }
    if (simonDebeSalir()) return -2;
    delay(5);
  }
  return -1;
}

void jugarSimon() {
  ledsLibres = false; callarBuzzer();
  for (int i = 0; i < N_LEDS; i++) digitalWrite(pinLed[i], LOW);
  registrar("simon_inicio");
  uint8_t seq[60];
  int nivel = 0;
  simonPantalla(-1, 0, "Listo?"); delay(1200);
  bool salir = false;
  while (!salir && nivel < 60) {
    seq[nivel++] = random(4);
    int vel = max(180, 450 - nivel * 15);
    delay(400);
    for (int k = 0; k < nivel; k++) { simonEncender(seq[k], vel, nivel - 1); delay(120); }
    simonPantalla(-1, nivel - 1, "Tu turno");
    for (int k = 0; k < nivel; k++) {
      int r = simonLeer(4000, nivel - 1);
      if (r == -2) { salir = true; break; }
      if (r != seq[k]) {   // error o tiempo agotado
        digitalWrite(PIN_BUZZER, HIGH); delay(400); digitalWrite(PIN_BUZZER, LOW);
        salir = true; break;
      }
    }
  }
  int puntos = max(0, nivel - 1);
  bool nuevo = puntos > simonRecord;
  if (nuevo) { simonRecord = puntos; prefs.putInt("simonRec", simonRecord); }
  registrar("simon", nuevo ? "nuevo record" : "", 0, puntos);
  ledsLibres = true;
  mostrar(nuevo ? "Nuevo record!" : "Fin del juego", String(puntos) + " pts", I_CHECK, nuevo ? E_FELIZ : E_CANSADO, 3500);
  despiertoHasta = millis() + 10000;
}

// ---------------------------------------------------------------------
//  Que hace cada boton
// ---------------------------------------------------------------------
uint32_t desayunoConfirmarHasta = 0;

void procesarBotones(time_t now) {
  tm t; localtime_r(&now, &t);
  for (int i = 0; i < N_BTN; i++) {
    if (corto[i] || largo[i]) {
      despiertoHasta = millis() + 15000;
      miraHacia(i);
      Serial.printf("[boton] BTN%d %s\n", i + 1, largo[i] ? "largo" : "corto");
    }
  }

  // BTN1: menu de 4 pantallas
  if (corto[B1_MENU]) {
    menuPagina = (menuPagina + 1) % 5;
    menuHasta = millis() + 10000;
    sonar(PAT_BIP);
  }
  if (menuPagina && millis() > menuHasta) menuPagina = 0;

  // Las demas funciones necesitan la hora
  bool algo = false;
  for (int i = 1; i < N_BTN; i++) algo |= corto[i] || largo[i];
  if (algo && !horaOK) { mostrar("Sin hora todavia", "", I_ALERTA, E_CANSADO, 2500); return; }
  if (!horaOK) return;
  time_t T = horaDosis(t);

  // BTN2: escritorio (toque = iniciar o ver tiempo, 2 s = terminar)
  if (largo[B2_ESCRITORIO]) {
    if (sesion) terminarSesion(now, "manual");
  } else if (corto[B2_ESCRITORIO]) {
    if (!sesion) iniciarSesion(now);
    else mostrar("Sesion: " + duracion(now - sesIni), "", I_MONITOR, E_NORMAL, 2500);
  }

  // BTN3: ya tome agua
  if (corto[B3_AGUA]) {
    bool eraAlerta = sesion && alertaEsc == AE_AGUA;
    registrar("agua_ok", eraAlerta ? "alerta" : (sesion ? "voluntario" : "sin sesion"), 0,
              eraAlerta ? (long)(now - alertaIni) : 0);
    aguaHoy++;
    if (sesion) { proxAgua = now + MIN(AGUA_CADA_MIN); ignoradasSeguidas = 0; if (eraAlerta) alertaEsc = AE_NINGUNA; }
    sonar(PAT_OK);
    mostrar("Agua registrada!", String(aguaHoy) + " hoy", I_GOTA, E_FELIZ, 2500);
  }

  // BTN4: ya me estire -> pausa de 5 min (o terminarla antes)
  if (corto[B4_ESTIRAR]) {
    if (sesion && alertaEsc == AE_PAUSA) {
      registrar("pausa_fin", "antes de tiempo", 0, (long)(now - (pausaFin - MIN(PAUSA_MIN))) / 60);
      estirHoy++; alertaEsc = AE_NINGUNA; proxEstirar = now + MIN(ESTIRAR_CADA_MIN);
      mostrar("Pausa terminada", "", I_CHECK, E_FELIZ, 2000);
    } else if (sesion) {
      bool eraAlerta = alertaEsc == AE_ESTIRAR;
      registrar("pausa_inicio", eraAlerta ? "alerta" : "voluntaria", 0, eraAlerta ? (long)(now - alertaIni) : 0);
      alertaEsc = AE_PAUSA; pausaFin = now + MIN(PAUSA_MIN); ignoradasSeguidas = 0;
      sonar(PAT_OK);
    } else {
      registrar("estiramiento", "sin sesion"); estirHoy++;
      mostrar("Estiramiento anotado", "", I_ESTIRAR, E_FELIZ, 2500);
    }
  }

  // BTN5: Simon (no durante alertas)
  if (corto[B5_SIMON]) {
    bool alertaPastilla = dosis.estado == 0 && now >= T;
    if (alertaPastilla || (sesion && alertaEsc != AE_NINGUNA)) {
      sonar(PAT_ERROR); mostrar("Primero la alerta", "", I_ALERTA, E_NORMAL, 2000);
    } else {
      jugarSimon();
    }
  }

  // BTN6: desayuno
  if (corto[B6_DESAYUNO]) {
    if (dosis.etapas & ET_DESAYUNO) {
      mostrar("Ya registrado", "", I_DESAYUNO, E_FELIZ, 2000);
    } else if (dosis.estado == 1 && (dosis.etapas & ET_AYUNO_OK)) {
      dosis.etapas |= ET_DESAYUNO; guardarDosis();
      registrar("desayuno", "", 0, (long)(now - dosis.tToma) / 60);
      sonar(PAT_OK); mostrar("Buen provecho!", hhmm(now), I_DESAYUNO, E_FELIZ, 3000);
    } else if (millis() < desayunoConfirmarHasta) {      // segunda vez: lo registra igual
      dosis.etapas |= ET_DESAYUNO; guardarDosis();
      registrar("desayuno_temprano", dosis.estado == 1 ? "antes del fin del ayuno" : "sin toma", 0,
                dosis.estado == 1 ? (long)(now - dosis.tToma) / 60 : 0);
      desayunoConfirmarHasta = 0;
      mostrar("Registrado (temprano)", "", I_DESAYUNO, E_TRISTE, 2500);
    } else {
      desayunoConfirmarHasta = millis() + 5000;
      sonar(PAT_ERROR);
      if (dosis.estado == 1) {
        long falta = (long)dosis.tToma + MIN(AYUNO_MIN) - (long)now;
        mostrar("Ayuno: faltan " + mmss(falta), "BTN6 otra", I_RELOJ, E_SORPRESA, 5000);
      } else {
        mostrar("Primero la pastilla", "BTN6 otra", I_PASTILLA, E_SORPRESA, 5000);
      }
    }
  }

  // BTN7: silenciar / posponer 10 min
  if (corto[B7_SILENCIO]) {
    callarBuzzer();
    if (dosis.estado == 0 && now >= T) {
      silenciadoHasta = now + MIN(SILENCIO_MIN);
      registrar("posponer", "pastilla", (long)(now - T) / 60, SILENCIO_MIN);
      mostrar("Silencio 10 min", "", I_CAMPANA, E_CANSADO, 2500);
    } else if (sesion && (alertaEsc == AE_AGUA || alertaEsc == AE_ESTIRAR)) {
      bool agua = alertaEsc == AE_AGUA;
      registrar("posponer", agua ? "agua" : "estirar", 0, SILENCIO_MIN);
      if (agua) proxAgua = now + MIN(SILENCIO_MIN); else proxEstirar = now + MIN(SILENCIO_MIN);
      alertaEsc = AE_NINGUNA;
      mostrar("Te aviso en 10 min", "", I_CAMPANA, E_CANSADO, 2500);
    } else {
      mostrar("Nada que silenciar", "", I_CAMPANA, E_NORMAL, 1500);
    }
  }
}

// ---------------------------------------------------------------------
//  Comandos por Monitor Serie (para probar)
// ---------------------------------------------------------------------
void imprimirEstado() {
  time_t now = time(nullptr);
  tm t; localtime_r(&now, &t);
  Serial.println("------ estado ------");
  Serial.printf("Hora: %s  WiFi: %s  Google: %s  Cola: %d\n", horaOK ? hhmm(now).c_str() : "--",
                WiFi.status() == WL_CONNECTED ? "OK" : "NO", estadoGoogle.c_str(), colaCount);
  Serial.printf("Dosis hoy: %s  estado=%d etapas=0x%02X  toma=%s\n", horaOK ? hhmm(horaDosis(t)).c_str() : "--",
                dosis.estado, dosis.etapas, dosis.tToma ? hhmm(dosis.tToma).c_str() : "-");
  Serial.printf("Sesion: %s  alerta=%d  agua en %lds  estirar en %lds\n", sesion ? "SI" : "no", alertaEsc,
                sesion ? (long)(proxAgua - now) : 0L, sesion ? (long)(proxEstirar - now) : 0L);
  Serial.printf("Racha %d  Record Simon %d  Modo rapido: %s  Tapa: %s\n", racha, simonRecord,
                modoRapido ? "SI" : "no", tapaCerrada ? "cerrada" : "abierta");
}

void comandosSerie() {
  if (!Serial.available()) return;
  char c = Serial.read();
  time_t now = time(nullptr);
  switch (c) {
    case 's': imprimirEstado(); break;
    case 'x':
      modoRapido = true; SEG_POR_MIN = 1;
      Serial.println("Modo RAPIDO: cada minuto dura 1 segundo (agua 30 s, estirar 60 s, ayuno 30 s, pausa 5 s).");
      if (sesion) { proxAgua = now + MIN(AGUA_CADA_MIN); proxEstirar = now + MIN(ESTIRAR_CADA_MIN); }
      break;
    case 'n':
      modoRapido = false; SEG_POR_MIN = 60; dosisForzada = 0;
      Serial.println("Modo normal.");
      if (sesion) { proxAgua = now + MIN(AGUA_CADA_MIN); proxEstirar = now + MIN(ESTIRAR_CADA_MIN); }
      break;
    case 'd':
      if (!horaOK) { Serial.println("Necesito la hora (WiFi)."); break; }
      dosis.estado = 0; dosis.etapas = 0; dosis.tToma = 0; silenciadoHasta = 0; guardarDosis();
      dosisForzada = now + 5;
      Serial.println("PRUEBA: la dosis de hoy sonara en 5 segundos (abre la tapa para registrarla).");
      break;
    case 'r':
      dosis.estado = 0; dosis.etapas = 0; dosis.tToma = 0; dosisForzada = 0; silenciadoHasta = 0; guardarDosis();
      Serial.println("Dosis de hoy reiniciada (vuelve al horario normal).");
      break;
    case 'g': probarGoogle(); break;
    case 'e': Serial.println(enviarCola() ? "Cola enviada." : "No se envio (WiFi o cola vacia)."); break;
    case 'b':
      if (fsOK) { LittleFS.remove(COLA); colaCount = 0; Serial.println("Cola borrada."); }
      break;
    case 'h':
      Serial.println("Comandos: s=estado  x=modo rapido  n=modo normal  d=probar dosis ahora  r=reiniciar dosis de hoy");
      Serial.println("          g=probar Google  e=enviar cola  b=borrar cola");
      break;
  }
}

// ---------------------------------------------------------------------
//  Setup y loop
// ---------------------------------------------------------------------
uint32_t tFrame = 0, tEnvio = 0, tLatido = 0, tPing = 0;
bool wifiAntes = false;

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Pastillero inteligente v1.0 ===  (escribe 'h' para ver comandos)");

  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
  for (int i = 0; i < N_LEDS; i++) { pinMode(pinLed[i], OUTPUT); digitalWrite(pinLed[i], LOW); }
  for (int i = 0; i < N_BTN; i++) {
    bool pullupExterno = (pinBtn[i] == 34 || pinBtn[i] == 35);
    pinMode(pinBtn[i], pullupExterno ? INPUT : INPUT_PULLUP);
    btn[i] = {false, false, 0, 0, false};
  }
  pinMode(PIN_HALL, INPUT);
  tapaCerrada = tapaLeida = digitalRead(PIN_HALL) == HALL_NIVEL_CERRADA;
  Serial.printf("[tapa] al arrancar: %s (nivel DO=%s)\n", tapaCerrada ? "CERRADA" : "ABIERTA",
                digitalRead(PIN_HALL) ? "HIGH" : "LOW");

  C_OJO = rgb(80, 200, 255); C_ALERTA = rgb(255, 70, 60); C_ROJO = rgb(230, 40, 40);
  C_AZUL = rgb(60, 120, 255); C_AGUA = rgb(70, 170, 255); C_VERDE = rgb(60, 210, 90);
  C_NARANJA = rgb(255, 140, 30); C_GRIS = rgb(120, 120, 130); C_CAFE = rgb(120, 70, 30);
  C_AMARILLO = rgb(255, 210, 60);

  tft.initR(TFT_INIT);
  tft.setRotation(TFT_ROTACION);
  tft.fillScreen(NEGRO);

  prefs.begin("pastillero", false);
  size_t n = prefs.getBytes("dosis", &dosis, sizeof(dosis));
  if (n != sizeof(dosis)) dosis = {0, 0, 0, 0, 0};
  racha = prefs.getInt("racha", 0);
  rachaDia = prefs.getInt("rachaDia", 0);
  simonRecord = prefs.getInt("simonRec", 0);

  fsOK = LittleFS.begin(true);
  if (!fsOK) Serial.println("[cola] ERROR: no se pudo montar LittleFS");
  contarCola();
  Serial.printf("[cola] %d eventos pendientes\n", colaCount);

  randomSeed(esp_random());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTzTime(ZONA_HORARIA, "pool.ntp.org", "time.google.com", "time.nist.gov");

  registrar("arranque", String("reset ") + (int)esp_reset_reason());
  mostrar("Hola!", "", I_NADA, E_FELIZ, 2000);
  despiertoHasta = millis() + 10000;
}

void loop() {
  uint32_t ms = millis();
  comandosSerie();
  leerBotones();
  leerHall();

  time_t now = time(nullptr);
  bool antes = horaOK;
  horaOK = now > 1700000000;
  if (horaOK && !antes) Serial.printf("[hora] sincronizada: %s\n", hhmm(now).c_str());

  if (horaOK) {
    tm t; localtime_r(&now, &t);
    nuevoDia(t);
    actualizarDosis(now, t);
    actualizarEscritorio(now, t);
  }
  procesarBotones(now);

  if (ms - tFrame >= 50) {          // ~20 cuadros por segundo
    tFrame = ms;
    dibujar(now);
    calcularLeds(now);
  }
  actualizarLeds();
  actualizarBuzzer();

  // Red: avisar cambios de WiFi, probar Google, enviar la cola, latido
  bool wifiOK = WiFi.status() == WL_CONNECTED;
  if (wifiOK != wifiAntes) {
    wifiAntes = wifiOK;
    Serial.printf("[wifi] %s\n", wifiOK ? ("conectado " + WiFi.localIP().toString()).c_str() : "desconectado");
    if (wifiOK) tPing = 0;
  }
  if (wifiOK && (tPing == 0 || ms - tPing > 6UL * 3600000UL)) { tPing = ms ? ms : 1; probarGoogle(); }
  if (ms - tEnvio > 10000) { tEnvio = ms; enviarCola(); }
  if (horaOK && ms - tLatido > 3600000UL) {
    tLatido = ms;
    registrar("latido", wifiOK ? String(WiFi.RSSI()) + " dBm" : String("sin wifi"), 0, colaCount);
  }
}
