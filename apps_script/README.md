# Google Apps Script

Los scripts van en el **mismo proyecto de Apps Script**, vinculado a la hoja de cálculo de los datos.

| Archivo | Qué hace |
|---|---|
| `Code.gs` | Recibe los eventos del ESP32 (`doPost`, valida el TOKEN), los guarda en la pestaña `eventos`, manda los avisos por Telegram y el resumen semanal. *Pendiente de subir.* |
| `etl_eda.gs` | ETL cada hora (`eventos_limpios`, `resumen_diario`) y EDA diario a las 21:00 (`eda`, `anomalias`, anomalías nuevas a Telegram). |
| `gemini_ia.gs` | Análisis diario con Gemini a las 21:30; escribe en `analisis_ia` y lo manda por Telegram. Solo envía datos agregados por día. |

## Propiedades del script

*Configuración del proyecto → Propiedades de la secuencia de comandos:*

| Propiedad | Para qué |
|---|---|
| `TOKEN` | El mismo de `config.h`; valida los envíos del ESP32 |
| `TELEGRAM_TOKEN`, `TELEGRAM_CHAT_ID` | Avisos por Telegram |
| `GEMINI_API_KEY` | Clave de Google AI Studio para el análisis |

## Activadores

Ejecuta una vez `instalarActivadoresETL` y `instalarActivadorGemini`. La hoja y el proyecto usan la zona horaria America/Costa_Rica.
