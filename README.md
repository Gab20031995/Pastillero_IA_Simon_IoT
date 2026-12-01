# Simón, el pastillero inteligente (IoT + IA)

Proyecto final del curso **Interacción Persona-Máquina** · Gabriel Corrales Mora · Prof. Ing. Jason Granados Bolaños · noviembre de 2026.

Simón es un pastillero con ESP32 para Luis, de 57 años, que toma una pastilla diaria para la tiroides en ayunas y vive lejos de sus hijos. **Abrir la tapa ya es el registro**: Luis no tiene que marcar nada en una app. Si no toma la pastilla, Simón escala el aviso: LED rojo, a los 15 minutos el buzzer, a los 30 un mensaje de Telegram a los hijos y a las 2 horas la dosis queda como omitida. Después de la toma marca el ayuno (LED naranja) y avisa cuándo puede desayunar (LED verde).

**Presentación:** https://gab20031995.github.io/Pastillero_IA_Simon_IoT/ (se activa con GitHub Pages; ver abajo).

![Arquitectura de Simón](docs/arquitectura.png)

## Qué hace la beta

| Función | Detalle |
|---|---|
| Control de tomas | Sensor Hall en la tapa; avisos escalonados: LED, buzzer, Telegram y dosis omitida |
| Ayuno | 30 minutos desde la toma real (LED naranja), luego "ya puede desayunar" (LED verde) |
| Modo escritorio | Sesión con un botón (LED azul): agua cada 30 min y estirarse cada 60 min |
| Juego Simón | Repetir la secuencia de colores con los botones |
| Ojos animados | Pantalla de 0.96" con ojos azules que cambian según la situación |

## Estructura del repositorio

```
├── firmware/         Firmware del ESP32 (Arduino / C++): pastillero.ino y config.example.h
├── apps_script/      Google Apps Script: ETL + EDA y análisis con Gemini (Code.gs pendiente)
├── wokwi/            Simulación del circuito en Wokwi (mismos pines que el prototipo)
└── docs/
    ├── index.html                              Presentación (HTML, un solo archivo)
    ├── Pastillero_inteligente_Proyecto_IPM.docx  Documento entregable
    └── arquitectura.png                        Diagrama del sistema
```

## Arquitectura

1. **ESP32** decide los avisos y el ayuno por sí mismo, aunque se caiga el WiFi; los eventos esperan en una cola en memoria flash (LittleFS).
2. Cada evento viaja por **HTTPS POST (JSON) con un token** a una aplicación web de **Google Apps Script** (`Code.gs`, `doPost`).
3. Apps Script lo guarda en **Google Sheets** (pestaña `eventos`) y manda avisos por **Telegram** a la familia.
4. **`apps_script/etl_eda.gs`** limpia y resume los datos cada hora (`eventos_limpios`, `resumen_diario`, `eda`, `anomalias`) y detecta anomalías cada noche.
5. Un informe de **Data Studio** (Looker Studio) muestra el dashboard de cuatro páginas: Pastilla, Escritorio, Calidad de datos y Análisis IA.
6. **`apps_script/gemini_ia.gs`** envía cada noche a **Gemini** solo datos agregados por día (nunca el nombre del medicamento) y guarda el análisis en `analisis_ia`.

## Hardware y pines

| Componente | Pin del ESP32 |
|---|---|
| Pantalla ST7735 0.96" (SPI) | SCL 18, SDA 23, RES 4, DC 16, CS 5 |
| Sensor Hall KY-024 (tapa) | 32 |
| LED rojo / naranja / verde / azul / blanco (220 Ω) | 26 / 12 / 25 / 21 / 22 |
| Buzzer activo | 27 |
| Botones BTN1–BTN7 | 17, 15, 34, 35, 14, 13, 33 (34 y 35 con pull-up externo de 220 Ω a 3.3 V) |

## Puesta en marcha

**Firmware** (ver `firmware/README.md`): Arduino IDE 2.3, core esp32 3.3.x, placa ESP32 Dev Module; librerías Adafruit GFX y Adafruit ST7735/ST7789. Copia `config.example.h` como `config.h` y completa WiFi, URL y TOKEN.

**Google Apps Script:** en el proyecto vinculado a la hoja de cálculo, agrega `etl_eda.gs` y `gemini_ia.gs` junto a `Code.gs`. En *Configuración del proyecto → Propiedades de la secuencia de comandos* define:

| Propiedad | Para qué |
|---|---|
| `TOKEN` | El mismo de `config.h`; valida los envíos del ESP32 |
| `TELEGRAM_TOKEN`, `TELEGRAM_CHAT_ID` | Avisos y anomalías por Telegram |
| `GEMINI_API_KEY` | Análisis diario con Gemini (Google AI Studio) |

Luego ejecuta una vez `instalarActivadoresETL` (ETL cada hora, EDA a las 21:00) e `instalarActivadorGemini` (21:30). La hoja y el proyecto usan la zona horaria America/Costa_Rica.

**Wokwi:** instrucciones en `wokwi/README.md`. Como Wokwi no trae la ST7735 ni el sensor Hall, la simulación usa una ILI9341 y un interruptor deslizante.

## Presentación en HTML

`docs/index.html` es la presentación de 10 minutos en un solo archivo, con el video y las fotos incluidos, así que funciona sin internet: descárgala y ábrela en Chrome.

- Flechas o barra espaciadora para avanzar; **F** para pantalla completa.
- Simón acompaña todas las diapositivas con sus ojos en video; un clic sobre él los pausa.

**Para verla en línea con GitHub Pages:** *Settings → Pages → Build and deployment → Source: Deploy from a branch → Branch: `main`, carpeta `/docs` → Save*. En uno o dos minutos queda en https://gab20031995.github.io/Pastillero_IA_Simon_IoT/.

## Resultados del piloto (19–30 nov 2026)

- 12 días evaluables, 668 eventos limpios, disponibilidad media del 99.6 %.
- Adherencia del **100 %**; ninguna toma ocurrió solo con el LED: la mitad necesitó el buzzer y 4 de 12 el aviso a los hijos.
- El retraso medio subió de 15.6 min en la primera semana a 28.8 min en los últimos 5 días: el aviso sonoro pierde efecto con la costumbre, así que Simón debe sonar antes y variar el aviso.

Es un solo usuario: los resultados son preliminares.

## Privacidad

Los datos de tomas son datos de salud sensibles (Ley 8968 de Costa Rica). Por eso el repositorio **no incluye datos del piloto, tokens ni claves**: `config.h` y las hojas de datos están en `.gitignore`, y las claves de Apps Script viven en las propiedades del script.

Simón es un apoyo para la rutina, no un dispositivo médico.
