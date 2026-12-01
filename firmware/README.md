# Firmware de Simón (ESP32)

> **Pendiente:** falta subir `pastillero.ino` y `config.example.h` desde el PC donde se compiló el prototipo.

Aquí va el firmware v1 que corre en el prototipo:

```
firmware/
└── pastillero/
    ├── pastillero.ino        ← lógica de tomas, ayuno, escritorio, juego Simón y motor de ojos
    └── config.example.h      ← plantilla de configuración, sin datos reales
```

## Configuración

`config.h` lleva datos privados (WiFi, URL de Apps Script y TOKEN), así que **no se sube al repositorio**; está en `.gitignore`.
Para compilar:

1. Copia `config.example.h` como `config.h` en la misma carpeta.
2. Completa tu WiFi, la URL de la aplicación web de Apps Script y el TOKEN.

## Entorno

- Arduino IDE 2.3, core esp32 3.3.x, placa **ESP32 Dev Module**, Monitor Serie a 115200 baudios.
- Librerías: Adafruit GFX y Adafruit ST7735 and ST7789.
- Pantalla: `tft.initR(INITR_MINI160x80)` y `setRotation(3)`.

## Modo prueba (Monitor Serie)

| Tecla | Acción |
|---|---|
| `x` | Tiempo acelerado (1 min = 1 s) |
| `d` | Dosis en 5 segundos |
| `r`, `n`, `s`, `g`, `e`, `b`, `h` | Otras pruebas del firmware |

Los eventos de prueba se envían con `prueba=1`; el ETL los excluye.
