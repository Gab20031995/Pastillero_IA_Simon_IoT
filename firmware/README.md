# Firmware de Simón (ESP32)

Firmware v1.0 que corre en el prototipo.

```
firmware/
└── pastillero/
    ├── pastillero.ino        Lógica de tomas, ayuno, escritorio, juego Simón, ojos y envío a Google
    └── config.example.h      Plantilla de configuración, sin datos reales
```

## Configuración

`config.h` lleva datos privados (WiFi, URL de Apps Script y TOKEN), así que **no se sube al repositorio**; está en `.gitignore`.

1. Copia `config.example.h` como `config.h` en la misma carpeta.
2. Completa `WIFI_SSID`, `WIFI_PASS`, `URL_SCRIPT` (la URL de la aplicación web de Apps Script, termina en `/exec`) y `TOKEN` (el mismo que en las propiedades del script).
3. Ajusta horarios, pantalla o nivel del sensor Hall si hace falta; cada opción está comentada.

## Entorno

- Arduino IDE 2.3, core esp32 3.3.x, placa **ESP32 Dev Module**, Monitor Serie a 115200 baudios.
- Librerías: Adafruit GFX Library y Adafruit ST7735 and ST7789 Library.
- Pantalla ST7735 de 0.96" (160×80): `TFT_INIT` = `INITR_MINI160x80`, `TFT_ROTACION` = 3.

## Cómo funciona

- **Pastilla:** una toma diaria (L–V 6:30, S–D 8:30). LED rojo y aviso en pantalla; a los 15 min suena el buzzer cada 20 s; a los 30 min se envía `aviso_familiar` (Telegram); a las 2 h la dosis queda `omitida`. Abrir hasta 90 min antes cuenta como toma; volver a abrir antes de 6 h se registra como `apertura_extra` (posible doble dosis).
- **Ayuno:** 30 min desde la toma real (LED naranja y reloj de arena); luego LED verde hasta registrar el desayuno o durante 3 h.
- **Escritorio:** solo con sesión iniciada; agua cada 30 min y estirarse cada 60 min, contados desde el inicio, entre las 7:00 (8:30 el fin de semana) y las 22:00. Tres avisos ignorados seguidos cierran la sesión como `sesion_olvidada`.
- **Datos:** cada evento se guarda en una cola en LittleFS y se envía por HTTPS (JSON con token) a Google Apps Script cada 10 s; si no hay WiFi espera en la cola. Cada hora manda un `latido` con la señal WiFi.

## Botones

| Botón | Toque | Mantener 2 s |
|---|---|---|
| BTN1 | Menú: Hoy, Escritorio, Racha, Conexión | |
| BTN2 | Iniciar sesión de escritorio (o ver su tiempo) | Terminar la sesión |
| BTN3 | Ya tomé agua | |
| BTN4 | Ya me estiré: pausa de 5 min | |
| BTN5 | Juego Simón | |
| BTN6 | Registrar desayuno (dos veces si es antes de tiempo) | |
| BTN7 | Silenciar o posponer 10 min | |

## Comandos de prueba (Monitor Serie)

| Tecla | Acción |
|---|---|
| `h` | Ver la lista de comandos |
| `s` | Estado actual |
| `x` / `n` | Modo rápido (1 min = 1 s) / modo normal |
| `d` | La dosis de hoy suena en 5 segundos |
| `r` | Reiniciar la dosis de hoy |
| `g` | Probar la conexión con Google (URL y TOKEN) |
| `e` / `b` | Enviar la cola ahora / borrar la cola |

Los eventos generados en modo rápido o con `d` se envían con `prueba=1`, y el ETL los excluye.
