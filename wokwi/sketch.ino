/*
  Simón – pastillero inteligente · prueba de hardware en Wokwi
  ------------------------------------------------------------
  Mismos pines que el prototipo real. Diferencias con el real:
   - La pantalla es una ILI9341 (Wokwi no trae la ST7735 de 0.96"); usa los mismos pines SPI.
   - El sensor Hall de la tapa se simula con un interruptor deslizante:
       izquierda = tapa cerrada · derecha = tapa abierta.
   - Las teclas 1 a 7 del teclado presionan BTN1 a BTN7.

  Qué hace (versión corta del flujo de la toma):
   1. Al iniciar llega la "hora de la pastilla": LED rojo parpadea.
   2. A los 15 s (simula 15 min) suena el buzzer. BTN7 lo silencia.
   3. Al abrir la tapa: toma registrada, LED naranja (ayuno) durante 10 s.
   4. Termina el ayuno: LED verde. BTN6 registra el desayuno.
   Extras: BTN2 enciende/apaga la sesión de escritorio (LED azul),
           BTN4 pausa (LED blanco 5 s).
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

// Pantalla (SPI): SCK 18, MOSI 23, CS 5, DC 16, RST 4
Adafruit_ILI9341 tft(5, 16, 4);

const int LED_ROJO = 26, LED_NARANJA = 12, LED_VERDE = 25, LED_AZUL = 21, LED_BLANCO = 22;
const int BUZZER = 27, HALL = 32;
const int BTN[7] = {17, 15, 34, 35, 14, 13, 33};   // BTN1..BTN7

const uint16_t AZUL_OJO = 0x041F;    // mismo azul del firmware real
const uint16_t BRILLO_OJO = 0xAF3F;

enum Estado { RECORDATORIO, AYUNO, DESAYUNO, LISTO };
Estado estado = RECORDATORIO;
unsigned long tEstado = 0, tPausa = 0;
bool escritorio = false, silencio = false;

void dibujarOjos(int dx) {
  tft.fillScreen(ILI9341_BLACK);
  for (int i = 0; i < 2; i++) {
    int x = 40 + i * 130;
    tft.fillRoundRect(x, 80, 90, 120, 34, AZUL_OJO);
    tft.fillRoundRect(x + 30 + dx, 120, 34, 50, 16, 0x0106);  // pupila
    tft.fillCircle(x + 22, 100, 9, BRILLO_OJO);
  }
}

bool presionado(int i) { return digitalRead(BTN[i]) == LOW; }

void cambiar(Estado e) {
  estado = e; tEstado = millis(); silencio = false;
  digitalWrite(LED_ROJO, LOW); digitalWrite(LED_NARANJA, LOW); digitalWrite(LED_VERDE, LOW);
  digitalWrite(BUZZER, LOW);
}

void setup() {
  Serial.begin(115200);
  int leds[] = {LED_ROJO, LED_NARANJA, LED_VERDE, LED_AZUL, LED_BLANCO, BUZZER};
  for (int p : leds) pinMode(p, OUTPUT);
  for (int i = 0; i < 7; i++) pinMode(BTN[i], (BTN[i] == 34 || BTN[i] == 35) ? INPUT : INPUT_PULLUP);
  pinMode(HALL, INPUT);
  tft.begin();
  tft.setRotation(1);
  dibujarOjos(0);
  cambiar(RECORDATORIO);
  Serial.println("Hora de la pastilla: LED rojo");
}

void loop() {
  unsigned long ahora = millis(), t = ahora - tEstado;
  bool tapaAbierta = digitalRead(HALL) == HIGH;

  switch (estado) {
    case RECORDATORIO:
      digitalWrite(LED_ROJO, (ahora / 400) % 2);
      if (t > 15000 && !silencio) digitalWrite(BUZZER, (ahora / 300) % 2);
      if (presionado(6)) { silencio = true; digitalWrite(BUZZER, LOW); Serial.println("BTN7: buzzer silenciado"); delay(200); }
      if (tapaAbierta) {
        Serial.printf("Toma registrada con %lu s de retraso\n", t / 1000);
        cambiar(AYUNO); digitalWrite(LED_NARANJA, HIGH); dibujarOjos(-10);
      }
      break;
    case AYUNO:
      if (t > 10000) { cambiar(DESAYUNO); digitalWrite(LED_VERDE, HIGH); dibujarOjos(10); Serial.println("Ya puede desayunar"); }
      break;
    case DESAYUNO:
      if (presionado(5)) { cambiar(LISTO); Serial.println("BTN6: desayuno registrado"); delay(200); }
      break;
    case LISTO:
      break;
  }

  if (presionado(1)) {                       // BTN2: sesión de escritorio
    escritorio = !escritorio;
    digitalWrite(LED_AZUL, escritorio);
    Serial.println(escritorio ? "Sesión de escritorio iniciada" : "Sesión de escritorio terminada");
    delay(250);
  }
  if (presionado(3)) { tPausa = ahora; Serial.println("BTN4: pausa de 5 s"); delay(200); }  // BTN4: pausa
  digitalWrite(LED_BLANCO, tPausa && ahora - tPausa < 5000);
  delay(20);
}
