// =====================================================================
//  config.example.h  -  Plantilla de configuracion
//  Pastillero inteligente - Gabriel Corrales
//
//  Copia este archivo como config.h (en la misma carpeta) y completa
//  tus datos. config.h NO se sube al repositorio (.gitignore).
// =====================================================================
#pragma once

// ---------------- WiFi (solo redes de 2.4 GHz) ----------------
#define WIFI_SSID   "NOMBRE_DE_TU_WIFI"
#define WIFI_PASS   "CLAVE_DE_TU_WIFI"

// ---------------- Google Apps Script ----------------
// URL de la "Aplicacion web" (termina en /exec) y el mismo TOKEN que pongas
// en las Propiedades del script.
#define URL_SCRIPT  "https://script.google.com/macros/s/PEGA_AQUI_TU_ID/exec"
#define TOKEN       "cambia-este-token-123"

// ---------------- Zona horaria ----------------
// Costa Rica = UTC-6 sin horario de verano  ->  "CST6"
#define ZONA_HORARIA "CST6"

// ---------------- Pastilla (una sola toma diaria) ----------------
#define DOSIS_LV_HORA     6     // lunes a viernes 6:30
#define DOSIS_LV_MIN      30
#define DOSIS_FS_HORA     8     // sabado y domingo 8:30
#define DOSIS_FS_MIN      30
#define AYUNO_MIN         30    // desde que REALMENTE abres la tapa
#define ALERTA_SONORA_MIN 15    // sin abrir -> suena el buzzer
#define AVISO_MIN         30    // sin abrir -> mensaje de Telegram
#define OMITIDA_MIN       120   // sin abrir -> dosis omitida
#define ANTICIPO_MIN      90    // abrir hasta 90 min antes cuenta como toma
#define EXTRA_HORAS       6     // abrir otra vez dentro de 6 h = posible doble dosis
#define VERDE_HORAS       3     // el LED verde se apaga solo despues de 3 h
#define SILENCIO_MIN      10    // BTN7 silencia / pospone 10 min

// ---------------- Escritorio ----------------
// Las rutinas empiezan a la hora de la dosis del fin de semana (8:30)
// o a las 7:00 entre semana, y terminan a las 22:00.
#define VENTANA_LV_HORA   7
#define VENTANA_LV_MIN    0
#define VENTANA_FIN_HORA  22
#define AGUA_CADA_MIN     30    // contado desde que inicias la sesion
#define ESTIRAR_CADA_MIN  60
#define PAUSA_MIN         5
#define RESPONDER_MIN     5     // tiempo para confirmar una alerta
#define REPETIR_MIN       10    // si la ignoras, se repite en 10 min
#define IGNORADAS_CIERRE  3     // 3 alertas seguidas ignoradas = sesion olvidada

// ---------------- Pantalla ST7735 0.96" 160x80 ----------------
// En el prototipo funciona INITR_MINI160x80 (con _PLUGIN la imagen sale
// corrida y el fondo no es negro). Si en tu pantalla los colores salen
// invertidos, prueba INITR_MINI160x80_PLUGIN.
#define TFT_INIT       INITR_MINI160x80
#define TFT_ROTACION   3        // 1 o 3 = horizontal (prueba la otra si sale al reves)

// ---------------- Sensor Hall (KY-024) ----------------
// Nivel que da el pin DO cuando la tapa esta CERRADA (iman cerca).
// Abre el Monitor Serie, abre y cierra la tapa y mira el mensaje
// "[tapa] nivel DO=..." para saber cual es. Si sale al reves, cambia LOW/HIGH.
#define HALL_NIVEL_CERRADA LOW

// ---------------- Pines (no cambiar si no cambiaste cables) ----------------
#define PIN_TFT_CS   5
#define PIN_TFT_DC   16
#define PIN_TFT_RST  4
#define PIN_HALL     32
#define PIN_ROJO     26
#define PIN_VERDE    25
#define PIN_NARANJA  12
#define PIN_AZUL     21
#define PIN_BLANCO   22
#define PIN_BUZZER   27
#define PIN_BTN1     17   // estado / menu
#define PIN_BTN2     15   // escritorio
#define PIN_BTN3     34   // ya tome agua   (pull-up externo)
#define PIN_BTN4     35   // ya me estire   (pull-up externo)
#define PIN_BTN5     14   // juego Simon
#define PIN_BTN6     13   // registrar desayuno
#define PIN_BTN7     33   // silenciar / posponer
