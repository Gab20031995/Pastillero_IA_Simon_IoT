# Simón en Wokwi – cómo abrirlo

1. Entra a https://wokwi.com, inicia sesión y crea un proyecto nuevo con **ESP32**.
2. Pestaña `diagram.json`: borra todo y pega el contenido de `diagram.json`.
3. Pestaña `sketch.ino`: pega el contenido de `sketch.ino`.
4. Botón `+` (o menú de archivos) → **New file** → `libraries.txt` y pega su contenido
   (Adafruit GFX Library y Adafruit ILI9341).
5. Pulsa ▶ (Start simulation).

## Qué hay en el diagrama (mismos pines que el prototipo real)

| Componente | Pin del ESP32 |
|---|---|
| LED rojo / naranja / verde / azul / blanco (con 220 Ω) | 26 / 12 / 25 / 21 / 22 |
| Buzzer | 27 |
| Tapa (sensor Hall) | 32 |
| BTN1 a BTN7 | 17, 15, 34, 35, 14, 13, 33 |
| Pull-ups de BTN3 y BTN4 (220 Ω a 3V3) | 34, 35 |
| Pantalla SPI | SCK 18, MOSI 23, CS 5, D/C 16, RST 4 |

## Diferencias con el prototipo físico

- **Pantalla:** Wokwi no trae la ST7735 de 0.96"; se usa una ILI9341 con los mismos pines SPI. El código de prueba dibuja los ojos azules con la librería ILI9341.
- **Sensor Hall:** Wokwi no tiene ese sensor; la tapa se simula con un interruptor deslizante (izquierda = cerrada, derecha = abierta).
- **Botonera:** las teclas 1 a 7 del teclado presionan BTN1 a BTN7.
- No hay protoboard: los cables van directo. Puedes acomodar las piezas arrastrándolas.

## Cómo probarlo

1. Al iniciar, el LED rojo parpadea (hora de la pastilla).
2. A los 15 s suena el buzzer; tecla **7** lo silencia.
3. Mueve el interruptor de la tapa a la derecha: LED naranja (ayuno de 10 s).
4. Luego se enciende el verde; tecla **6** registra el desayuno.
5. Tecla **2**: sesión de escritorio (LED azul). Tecla **4**: pausa de 5 s (LED blanco).
