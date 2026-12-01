/**
 * ============================================================================
 *  gemini_ia.gs  —  Pastillero inteligente (Gabriel Corrales)
 *  Análisis con IA (Gemini) sobre los datos que ya limpia etl_eda.gs.
 * ============================================================================
 *
 *  Flujo (una vez al día, ~21:30, después del EDA de las 21:00):
 *
 *    resumen_diario + eda (hallazgos)  ──>  Gemini (API)  ──>  pestaña "analisis_ia"
 *                                                          └─>  Telegram
 *
 *  Privacidad: a Gemini solo se envían AGREGADOS diarios (retraso, nivel de
 *  recordatorio, minutos de escritorio, etc.). Nunca nombres, correo, ni el
 *  nombre del medicamento: en el prompt es "la pastilla".
 *
 *  Requisitos:
 *   - Propiedad del script GEMINI_API_KEY (clave de Google AI Studio).
 *   - etl_eda.gs en el mismo proyecto (genera resumen_diario y eda).
 *   - Para Telegram: TELEGRAM_TOKEN y TELEGRAM_CHAT_ID (las mismas de Code.gs).
 *
 *  Funciones para ejecutar a mano:
 *   - probarGemini()             → verifica la clave y el modelo (respuesta corta).
 *   - analizarConGemini()        → hace el análisis completo ahora.
 *   - instalarActivadorGemini()  → lo programa todos los días ~21:30.
 *   - quitarActivadorGemini()    → borra solo ese activador.
 * ============================================================================
 */

const IA_CFG = {
  HOJA_SALIDA: 'analisis_ia',
  HOJA_DIARIA: 'resumen_diario',
  HOJA_EDA: 'eda',
  ZONA: 'America/Costa_Rica',

  // 'auto' = el script elige el modelo Flash estable más reciente disponible
  // para tu clave. También puedes fijar uno, p. ej. 'gemini-2.5-flash'.
  MODELO: 'auto',
  TEMPERATURA: 0.3,

  DIAS_A_ANALIZAR: 14,     // últimos N días de resumen_diario
  HORA: 21,                // activador diario (hora local)
  MINUTO: 30,
  TELEGRAM: true,

  // Columnas de resumen_diario que se envían (solo agregados).
  COLUMNAS: [
    'fecha', 'dia_semana', 'es_fin_semana', 'hora_programada', 'estado_toma', 'hora_toma',
    'retraso_min', 'nivel_recordatorio', 'posposiciones', 'avisos_familiares', 'aperturas_extra',
    'ayuno_cumplido', 'ayuno_roto', 'sesiones', 'minutos_escritorio', 'alertas_escritorio',
    'recordatorios_ignorados', 'tasa_respuesta_pct', 'agua_atendida', 'estiramientos',
    'sesiones_olvidadas', 'pausas', 'sin_datos', 'disponibilidad_pct', 'wifi_rssi_media'
  ],
  // Secciones de la pestaña eda que se envían como contexto.
  SECCIONES_EDA: /^(5|5b|6|8|8b|9|10)\./
};

const IA_COLS_SALIDA = ['fecha_analisis', 'orden', 'tema', 'texto', 'confianza', 'dias_analizados', 'modelo'];

/** Temas que Gemini debe devolver (en este orden), con su título para el dashboard. */
const IA_TEMAS = [
  ['resumen', 'Resumen'],
  ['patron_pastilla', 'Patrón de la toma'],
  ['recordatorio_efectivo', 'Qué recordatorio funciona'],
  ['habitos_escritorio', 'Hábitos de escritorio'],
  ['calidad_datos', 'Calidad de los datos'],
  ['mejora_interfaz', 'Qué cambiar en la interfaz'],
  ['decision_automatizable', 'Qué se podría automatizar'],
  ['alerta', 'Alerta']
];


/* ===========================================================================
 *  PUNTOS DE ENTRADA
 * ======================================================================== */

/** Prueba rápida: confirma que la clave funciona y muestra el modelo elegido. */
function probarGemini() {
  const modelo = iaModelo_();
  const r = iaLlamar_(modelo, 'Responde solo con la palabra OK.', null, null);
  Logger.log('Modelo: %s → respuesta: %s', modelo, r.texto);
}

/** Análisis completo: lee los datos, consulta a Gemini, escribe y avisa. */
function analizarConGemini() {
  const ss = SpreadsheetApp.getActiveSpreadsheet() ||
    SpreadsheetApp.openById(typeof ETL_CFG !== 'undefined' ? ETL_CFG.SPREADSHEET_ID : '');
  const datos = iaLeerDatos_(ss, IA_CFG);
  if (!datos.filas.length) { Logger.log('No hay filas en %s; nada que analizar.', IA_CFG.HOJA_DIARIA); return; }

  const p = iaConstruirPrompt_(datos, IA_CFG);
  const modelo = iaModelo_();
  const r = iaLlamar_(modelo, p.usuario, p.sistema, iaEsquema_());
  const res = iaParsear_(r.texto);

  const ahora = new Date();
  const filas = IA_TEMAS.map(function (t, i) {
    return [ahora, i + 1, t[1], String(res[t[0]] || '').trim(), res.confianza || '', datos.filas.length, modelo];
  }).filter(function (f) { return f[3] !== '' || f[2] !== 'Alerta'; });
  iaAgregarFilas_(ss, filas);

  if (IA_CFG.TELEGRAM) iaTelegram_(iaMensaje_(res, datos.filas.length));
  Logger.log('Análisis IA guardado (%s temas, modelo %s, confianza %s).', filas.length, modelo, res.confianza);
}

function instalarActivadorGemini() {
  quitarActivadorGemini();
  ScriptApp.newTrigger('analizarConGemini').timeBased()
    .atHour(IA_CFG.HORA).nearMinute(IA_CFG.MINUTO).everyDays(1).inTimezone(IA_CFG.ZONA).create();
  Logger.log('Activador creado: analizarConGemini diario ~%s:%s.', IA_CFG.HORA, IA_CFG.MINUTO);
}

function quitarActivadorGemini() {
  ScriptApp.getProjectTriggers().forEach(function (t) {
    if (t.getHandlerFunction() === 'analizarConGemini') ScriptApp.deleteTrigger(t);
  });
}


/* ===========================================================================
 *  DATOS Y PROMPT (funciones puras salvo iaLeerDatos_)
 * ======================================================================== */

function iaLeerDatos_(ss, cfg) {
  const hd = ss.getSheetByName(cfg.HOJA_DIARIA);
  if (!hd) throw new Error('No existe la pestaña ' + cfg.HOJA_DIARIA + '. Ejecuta primero ejecutarETL.');
  const vd = hd.getDataRange().getDisplayValues();
  const he = ss.getSheetByName(cfg.HOJA_EDA);
  const ve = he ? he.getDataRange().getDisplayValues() : [];
  return iaPrepararDatos_(vd, ve, cfg);
}

/** Filtra columnas permitidas y los últimos N días; extrae las secciones útiles del EDA. */
function iaPrepararDatos_(valoresDiario, valoresEda, cfg) {
  const enc = (valoresDiario[0] || []).map(function (h) { return String(h).trim(); });
  const idx = cfg.COLUMNAS.map(function (c) { return enc.indexOf(c); });
  const cols = cfg.COLUMNAS.filter(function (c, i) { return idx[i] >= 0; });
  const filas = valoresDiario.slice(1)
    .filter(function (r) { return String(r[enc.indexOf('fecha')] || '').trim() !== ''; })
    .slice(-cfg.DIAS_A_ANALIZAR)
    .map(function (r) { return idx.filter(function (i) { return i >= 0; }).map(function (i) { return r[i]; }); });

  const encE = (valoresEda[0] || []).map(function (h) { return String(h).trim(); });
  const cS = encE.indexOf('seccion'), cM = encE.indexOf('metrica'), cV = encE.indexOf('valor'), cD = encE.indexOf('detalle');
  const eda = cS < 0 ? [] : valoresEda.slice(1)
    .filter(function (r) { return cfg.SECCIONES_EDA.test(String(r[cS])); })
    .map(function (r) { return [r[cS], r[cM], r[cV], cD >= 0 ? r[cD] : '']; });

  return { columnas: cols, filas: filas, eda: eda };
}

function iaConstruirPrompt_(d, cfg) {
  const sistema = [
    'Eres un analista de datos de un proyecto universitario de Interacción Persona-Máquina (IPM).',
    'Analizas los datos de un pastillero inteligente con ESP32 que usa una sola persona.',
    'Contexto del dispositivo:',
    '- Una pastilla diaria. Hora programada: 06:30 de lunes a viernes, 08:30 sábado y domingo.',
    '- Escalamiento si no se toma: LED rojo a la hora programada; buzzer a los 15 min; aviso por Telegram a un familiar a los 30 min; "omitida" a los 120 min.',
    '- nivel_recordatorio indica en qué fase se tomó: "antes de la alarma", "LED", "buzzer", "aviso familiar", "omitida", "sin registro".',
    '- Tras la toma hay 30 min de ayuno (ayuno_cumplido=1 si se respetó; ayuno_roto=1 si desayunó antes).',
    '- Modo escritorio (solo si la persona inicia sesión): recordatorio de agua cada 30 min y de estirarse cada 60 min. Cada "agua" son 2–3 sorbos, no un vaso.',
    '- disponibilidad_pct = % de horas del día con señal del dispositivo; wifi_rssi_media en dBm (> -67 bueno, < -80 débil).',
    'Reglas:',
    '- Básate SOLO en los datos entregados. Cita números concretos (días, minutos, porcentajes).',
    '- Si hay menos de 7 días con datos, dilo y usa confianza "baja".',
    '- No des consejos médicos ni sobre la dosis; habla solo de adherencia y de la interacción con el dispositivo.',
    '- Escribe en español de Costa Rica, frases cortas y claras. Cada campo en 1 a 3 oraciones.',
    '- "alerta" queda vacío si no hay nada urgente (por ejemplo, días seguidos sin toma o dispositivo apagado).'
  ].join('\n');

  const tabla = [d.columnas.join(',')].concat(d.filas.map(function (r) {
    return r.map(function (v) { return String(v).replace(/,/g, '.'); }).join(',');
  })).join('\n');
  const eda = d.eda.map(function (r) { return r.join(' | '); }).join('\n');

  const usuario = [
    'Datos diarios (últimos ' + d.filas.length + ' días, CSV):',
    tabla,
    '',
    'Resultados del EDA automático (seccion | metrica | valor | detalle):',
    eda || '(sin EDA)',
    '',
    'Pregunta principal del proyecto: ¿Qué días me atraso más con la pastilla y qué nivel de recordatorio hace que realmente la tome?',
    'Devuelve el JSON pedido.'
  ].join('\n');

  return { sistema: sistema, usuario: usuario };
}

/** Esquema de salida estructurada (JSON) para Gemini. */
function iaEsquema_() {
  const props = {};
  IA_TEMAS.forEach(function (t) { props[t[0]] = { type: 'STRING' }; });
  props.confianza = { type: 'STRING', enum: ['baja', 'media', 'alta'] };
  return {
    type: 'OBJECT',
    properties: props,
    required: IA_TEMAS.map(function (t) { return t[0]; }).concat(['confianza'])
  };
}

/** Acepta JSON puro o envuelto en ```json ... ```. */
function iaParsear_(texto) {
  let s = String(texto || '').trim();
  const m = s.match(/```(?:json)?\s*([\s\S]*?)```/);
  if (m) s = m[1].trim();
  try { return JSON.parse(s); } catch (e) {
    return { resumen: s.slice(0, 1500), confianza: 'baja' };
  }
}

function iaMensaje_(res, dias) {
  const L = ['🤖 Análisis IA del pastillero (' + dias + ' días, confianza ' + (res.confianza || '?') + ')'];
  if (res.alerta) L.push('⚠️ ' + res.alerta);
  if (res.resumen) L.push(res.resumen);
  if (res.recordatorio_efectivo) L.push('🔔 ' + res.recordatorio_efectivo);
  if (res.mejora_interfaz) L.push('💡 ' + res.mejora_interfaz);
  return L.join('\n\n');
}


/* ===========================================================================
 *  GEMINI API
 * ======================================================================== */

const IA_URL = 'https://generativelanguage.googleapis.com/v1beta/';

function iaClave_() {
  const k = PropertiesService.getScriptProperties().getProperty('GEMINI_API_KEY');
  if (!k) throw new Error('Falta la propiedad GEMINI_API_KEY (Configuración del proyecto > Propiedades de la secuencia de comandos).');
  return k;
}

/**
 * Devuelve el modelo a usar. Con MODELO='auto' consulta la lista de modelos de
 * tu clave y elige el Flash estable más reciente (lo guarda para no repetir).
 */
function iaModelo_() {
  if (IA_CFG.MODELO && IA_CFG.MODELO !== 'auto') return IA_CFG.MODELO;
  const props = PropertiesService.getScriptProperties();
  const guardado = props.getProperty('GEMINI_MODELO_ACTIVO');
  if (guardado) return guardado;
  const elegido = iaElegirModelo_(iaListarModelos_());
  props.setProperty('GEMINI_MODELO_ACTIVO', elegido);
  return elegido;
}

function iaListarModelos_() {
  const r = UrlFetchApp.fetch(IA_URL + 'models?pageSize=200', {
    headers: { 'x-goog-api-key': iaClave_() }, muteHttpExceptions: true
  });
  if (r.getResponseCode() !== 200) throw new Error('No pude listar modelos (' + r.getResponseCode() + '): ' + r.getContentText().slice(0, 300));
  return (JSON.parse(r.getContentText()).models || []);
}

/** Función pura: elige el mejor "gemini-X-flash" estable con generateContent. */
function iaElegirModelo_(modelos) {
  const ok = modelos.filter(function (m) {
    const n = String(m.name || '').replace('models/', '');
    return (m.supportedGenerationMethods || []).indexOf('generateContent') >= 0 &&
      /^gemini-\d+(\.\d+)?-flash$/.test(n);
  }).map(function (m) { return String(m.name).replace('models/', ''); });
  if (!ok.length) {
    const cualquiera = modelos.filter(function (m) {
      return (m.supportedGenerationMethods || []).indexOf('generateContent') >= 0 && /flash/.test(m.name) && !/(image|tts|live|audio)/.test(m.name);
    });
    if (!cualquiera.length) throw new Error('Tu clave no tiene modelos Gemini Flash disponibles.');
    return String(cualquiera[0].name).replace('models/', '');
  }
  ok.sort(function (a, b) { return parseFloat(b.split('-')[1]) - parseFloat(a.split('-')[1]); });
  return ok[0];
}

/** Llama a generateContent. Reintenta una vez si hay límite de uso (429) o error 5xx. */
function iaLlamar_(modelo, textoUsuario, textoSistema, esquema) {
  const cuerpo = {
    contents: [{ role: 'user', parts: [{ text: textoUsuario }] }],
    generationConfig: { temperature: IA_CFG.TEMPERATURA }
  };
  if (textoSistema) cuerpo.systemInstruction = { parts: [{ text: textoSistema }] };
  if (esquema) {
    cuerpo.generationConfig.responseMimeType = 'application/json';
    cuerpo.generationConfig.responseSchema = esquema;
  }
  const opciones = {
    method: 'post', contentType: 'application/json',
    headers: { 'x-goog-api-key': iaClave_() },
    payload: JSON.stringify(cuerpo), muteHttpExceptions: true
  };
  let r = UrlFetchApp.fetch(IA_URL + 'models/' + modelo + ':generateContent', opciones);
  let code = r.getResponseCode();
  if (code === 429 || code >= 500) { Utilities.sleep(20000); r = UrlFetchApp.fetch(IA_URL + 'models/' + modelo + ':generateContent', opciones); code = r.getResponseCode(); }
  if (code === 404 && IA_CFG.MODELO === 'auto') {
    PropertiesService.getScriptProperties().deleteProperty('GEMINI_MODELO_ACTIVO'); // se elige otro la próxima vez
  }
  if (code !== 200) throw new Error('Gemini respondió ' + code + ': ' + r.getContentText().slice(0, 400));
  const j = JSON.parse(r.getContentText());
  const partes = (((j.candidates || [])[0] || {}).content || {}).parts || [];
  const texto = partes.map(function (p) { return p.text || ''; }).join('');
  if (!texto) throw new Error('Gemini no devolvió texto: ' + r.getContentText().slice(0, 400));
  return { texto: texto, uso: j.usageMetadata || {} };
}


/* ===========================================================================
 *  SALIDA
 * ======================================================================== */

/** Agrega filas al historial (no borra análisis anteriores). */
function iaAgregarFilas_(ss, filas) {
  let sh = ss.getSheetByName(IA_CFG.HOJA_SALIDA);
  if (!sh) sh = ss.insertSheet(IA_CFG.HOJA_SALIDA);
  if (sh.getLastRow() === 0) {
    sh.getRange(1, 1, 1, IA_COLS_SALIDA.length).setValues([IA_COLS_SALIDA]).setFontWeight('bold');
    sh.setFrozenRows(1);
  }
  // Borra la fila de marcador "pendiente" (la que permite conectar Data Studio antes del primer análisis).
  for (let r = sh.getLastRow(); r >= 2; r--) {
    if (String(sh.getRange(r, IA_COLS_SALIDA.indexOf('modelo') + 1).getValue()) === 'pendiente') sh.deleteRow(r);
  }
  const inicio = sh.getLastRow() + 1;
  sh.getRange(inicio, 4, filas.length, 1).setNumberFormat('@'); // texto tal cual
  sh.getRange(inicio, 1, filas.length, IA_COLS_SALIDA.length).setValues(filas);
  sh.getRange(inicio, 1, filas.length, 1).setNumberFormat('yyyy-mm-dd hh:mm');
  sh.getRange(inicio, 4, filas.length, 1).setWrap(true);
}

function iaTelegram_(texto) {
  const p = PropertiesService.getScriptProperties();
  const token = p.getProperty('TELEGRAM_TOKEN'), chat = p.getProperty('TELEGRAM_CHAT_ID');
  if (!token || !chat) { Logger.log('Telegram sin configurar.'); return; }
  UrlFetchApp.fetch('https://api.telegram.org/bot' + token + '/sendMessage', {
    method: 'post', payload: { chat_id: chat, text: texto.slice(0, 4000) }, muteHttpExceptions: true
  });
}
