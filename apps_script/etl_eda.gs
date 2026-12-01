/**
 * ============================================================================
 *  etl_eda.gs  —  Pastillero inteligente (Gabriel Corrales)
 *  ETL + EDA automatizado sobre la hoja "eventos" que llena el ESP32.
 * ============================================================================
 *
 *  Arquitectura (todo en Google):
 *
 *    ESP32 ──POST──> Code.gs (doPost) ──> hoja "eventos"            (capa cruda)
 *                                              │
 *                       ejecutarETL (cada hora) ▼
 *                    "eventos_limpios"  +  "resumen_diario"          (capa limpia)
 *                                              │
 *                   EDA (cada hora, alertas 1 vez al día) ▼
 *                         "eda"  +  "anomalias"  ──> Telegram         (análisis)
 *                                              │
 *                                              ▼
 *                                       Looker Studio                 (dashboard)
 *
 *  Reglas de diseño:
 *   - La hoja "eventos" NUNCA se modifica: el ETL solo la lee. Si algo sale mal,
 *     basta con volver a correr el ETL; las pestañas de salida se regeneran.
 *   - Este archivo convive con Code.gs en el mismo proyecto. Todo lo global lleva
 *     prefijo ETL_/etl para no chocar con nombres de Code.gs.
 *   - Usa las mismas propiedades del script que Code.gs para Telegram:
 *     TELEGRAM_TOKEN y TELEGRAM_CHAT_ID.
 *
 *  Funciones que se ejecutan a mano desde el editor:
 *   - ejecutarETL()            → regenera todas las pestañas (sin Telegram).
 *   - ejecutarEDA()            → igual que ejecutarETL + envía anomalías nuevas por Telegram.
 *   - instalarActivadoresETL() → crea los activadores (cada hora + diario) y corre el ETL.
 *   - quitarActivadoresETL()   → borra solo los activadores de este archivo.
 * ============================================================================
 */

/** Configuración. Lo único que normalmente hay que tocar es FECHA_INICIO_REAL. */
const ETL_CFG = {
  // Respaldo por si el script no está vinculado a la hoja (normalmente no se usa).
  SPREADSHEET_ID: '1L5X0xTX_WbSHb8pzBYPZcTT0kn-AtNKEbgjPhTBdNIw',

  HOJA_CRUDA: 'eventos',
  HOJA_LIMPIA: 'eventos_limpios',
  HOJA_DIARIA: 'resumen_diario',
  HOJA_EDA: 'eda',
  HOJA_ANOM: 'anomalias',

  ZONA: 'America/Costa_Rica',

  // Día en que empieza el uso real ('yyyy-MM-dd'). Todo lo anterior (pruebas de
  // banco, modo x, etc.) queda fuera del análisis. Vacío = usar todo.
  FECHA_INICIO_REAL: '',
  // Las filas con prueba=1 se excluyen salvo que esto sea true.
  INCLUIR_PRUEBAS: false,

  // Horario de la pastilla (igual que config.h del firmware).
  HORA_TOMA_LV: '06:30',
  HORA_TOMA_SD: '08:30',
  // Escalamiento de recordatorios (minutos después de la hora programada).
  MIN_BUZZER: 15,   // a partir de aquí suena el buzzer
  MIN_AVISO: 30,    // a partir de aquí se avisa al familiar
  MIN_OMITIDA: 120, // a partir de aquí la dosis se da por omitida

  // Activador diario de EDA + alertas (hora local, 0-23).
  HORA_EDA: 21,

  // Alertas por Telegram.
  TELEGRAM_ALERTAS: true,
  DIAS_ALERTA: 2,          // solo se avisan anomalías de los últimos N días
  // Umbrales de anomalías.
  TEMP_CHIP_MAX: 80,       // °C del sensor interno del ESP32
  LATENCIA_MAX_MIN: 60,    // minutos entre el evento y su llegada a la hoja
  REINICIOS_MAX: 3,        // reinicios del ESP32 en un mismo día
  RSSI_MIN: -80,           // dBm promedio del día por debajo = WiFi débil
  DISPONIBILIDAD_MIN: 80,  // % de horas del día con señal
  MIN_MUESTRAS_ATIPICO: 5  // mínimo de días con toma para calcular atípicos
};

const ETL_DIAS = ['Lunes', 'Martes', 'Miércoles', 'Jueves', 'Viernes', 'Sábado', 'Domingo'];

const ETL_COLS_LIMPIA = [
  'id', 'fecha_hora', 'fecha', 'hora', 'minuto', 'hora_txt', 'dia_num', 'dia_semana',
  'es_fin_semana', 'tipo', 'categoria', 'detalle', 'retraso_min', 'valor', 'temp_chip_c',
  'prueba', 'hora_estimada', 'recibido', 'latencia_envio_min', 'wifi_rssi'
];

const ETL_COLS_DIARIA = [
  'fecha', 'dia_num', 'dia_semana', 'es_fin_semana', 'hora_programada',
  'estado_toma', 'tomo', 'hora_toma', 'retraso_min', 'nivel_recordatorio', 'nivel_orden',
  'avisos_familiares', 'posposiciones', 'aperturas_extra', 'ayuno_cumplido', 'ayuno_roto',
  'sesiones', 'minutos_escritorio', 'sesiones_olvidadas', 'pausas',
  'alertas_escritorio', 'recordatorios_ignorados', 'tasa_respuesta_pct',
  'agua_atendida', 'estiramientos',
  'partidas_simon', 'record_simon',
  'reinicios', 'eventos_total', 'sin_datos', 'horas_con_senal', 'disponibilidad_pct',
  'wifi_rssi_media', 'temp_chip_media', 'temp_chip_max', 'latencia_media_min', 'latencia_max_min'
];

const ETL_COLS_ANOM = ['fecha', 'tipo_anomalia', 'severidad', 'descripcion', 'valor'];
// 'orden' conserva el orden del reporte (Looker Studio ordena el texto alfabéticamente).
const ETL_COLS_EDA = ['orden', 'seccion', 'metrica', 'valor', 'detalle'];


/* ===========================================================================
 *  PUNTOS DE ENTRADA
 * ======================================================================== */

/** Regenera eventos_limpios, resumen_diario, eda y anomalias. Sin Telegram. */
function ejecutarETL() {
  return etlCorrer_(false);
}

/** Igual que ejecutarETL, y además manda por Telegram las anomalías nuevas. */
function ejecutarEDA() {
  return etlCorrer_(ETL_CFG.TELEGRAM_ALERTAS);
}

/** Crea los activadores: ETL cada hora y EDA + alertas una vez al día. */
function instalarActivadoresETL() {
  quitarActivadoresETL();
  ScriptApp.newTrigger('ejecutarETL').timeBased().everyHours(1).create();
  ScriptApp.newTrigger('ejecutarEDA').timeBased()
    .atHour(ETL_CFG.HORA_EDA).everyDays(1).inTimezone(ETL_CFG.ZONA).create();
  Logger.log('Activadores creados: ejecutarETL (cada hora) y ejecutarEDA (diario ~%s:00).',
    ETL_CFG.HORA_EDA);
  ejecutarETL();
}

/** Borra solo los activadores de este archivo (no toca los de Code.gs). */
function quitarActivadoresETL() {
  ScriptApp.getProjectTriggers().forEach(function (t) {
    const f = t.getHandlerFunction();
    if (f === 'ejecutarETL' || f === 'ejecutarEDA') ScriptApp.deleteTrigger(t);
  });
}


/* ===========================================================================
 *  ORQUESTACIÓN
 * ======================================================================== */

function etlCorrer_(enviarAlertas) {
  const lock = LockService.getScriptLock();
  if (!lock.tryLock(30 * 1000)) {
    Logger.log('Otra ejecución del ETL está en curso; se omite esta.');
    return;
  }
  try {
    const t0 = Date.now();
    if (Session.getScriptTimeZone() !== ETL_CFG.ZONA) {
      Logger.log('AVISO: la zona horaria del proyecto es %s; debería ser %s ' +
        '(Configuración del proyecto). Las horas pueden salir corridas.',
        Session.getScriptTimeZone(), ETL_CFG.ZONA);
    }
    const ss = SpreadsheetApp.getActiveSpreadsheet() || SpreadsheetApp.openById(ETL_CFG.SPREADSHEET_ID);
    const cruda = ss.getSheetByName(ETL_CFG.HOJA_CRUDA);
    if (!cruda) throw new Error('No existe la hoja "' + ETL_CFG.HOJA_CRUDA + '".');

    const ahora = new Date();
    const valores = cruda.getDataRange().getValues();

    // 1) Extraer + transformar
    const t = etlTransformar_(valores, ETL_CFG);
    // 2) Agregar por día
    const diario = etlResumenDiario_(t.eventos, ETL_CFG, ahora);
    // 3) EDA + anomalías
    const eda = etlEDA_(t.eventos, diario, t.stats, ETL_CFG, ahora);

    // 4) Cargar
    etlEscribir_(ss, ETL_CFG.HOJA_LIMPIA, ETL_COLS_LIMPIA,
      t.eventos.map(function (e) { return etlFila_(e, ETL_COLS_LIMPIA); }),
      { fecha_hora: 'yyyy-mm-dd hh:mm:ss', recibido: 'yyyy-mm-dd hh:mm:ss', fecha: 'yyyy-mm-dd' });
    etlEscribir_(ss, ETL_CFG.HOJA_DIARIA, ETL_COLS_DIARIA,
      diario.map(function (d) { return etlFila_(d, ETL_COLS_DIARIA); }),
      { fecha: 'yyyy-mm-dd' });
    etlEscribir_(ss, ETL_CFG.HOJA_ANOM, ETL_COLS_ANOM,
      eda.anomalias.map(function (a) { return etlFila_(a, ETL_COLS_ANOM); }),
      { fecha: 'yyyy-mm-dd' });
    etlEscribir_(ss, ETL_CFG.HOJA_EDA, ETL_COLS_EDA, eda.reporte, { valor: '@' });

    // 5) Alertas
    let enviadas = 0;
    if (enviarAlertas) enviadas = etlEnviarAnomalias_(eda.anomalias, ETL_CFG, ahora);

    Logger.log('ETL OK en %s s: %s filas crudas → %s eventos limpios, %s días, %s anomalías (%s enviadas).',
      ((Date.now() - t0) / 1000).toFixed(1), t.stats.filas_crudas, t.eventos.length,
      diario.length, eda.anomalias.length, enviadas);
  } finally {
    lock.releaseLock();
  }
}


/* ===========================================================================
 *  T — TRANSFORMACIÓN (funciones puras, sin acceso a Sheets)
 * ======================================================================== */

/**
 * Limpia la hoja cruda.
 * @param {Array<Array>} valores  getValues() de "eventos", con encabezado en la fila 0.
 * @return {{eventos: Object[], stats: Object}}
 */
function etlTransformar_(valores, cfg) {
  const enc = (valores[0] || []).map(function (h) { return String(h).trim().toLowerCase(); });
  const col = function (n) { return enc.indexOf(n); };
  const C = {
    fh: col('fecha_hora'), tipo: col('tipo'), det: col('detalle'), ret: col('retraso_min'),
    val: col('valor'), temp: col('temp_c'), pru: col('prueba'), ts: col('ts'), rec: col('recibido')
  };
  if (C.tipo < 0) throw new Error('No encuentro la columna "tipo" en "' + cfg.HOJA_CRUDA + '".');

  const stats = {
    filas_crudas: Math.max(valores.length - 1, 0), filas_vacias: 0, sin_fecha: 0,
    pruebas_excluidas: 0, antes_inicio: 0, duplicados: 0, hora_estimada: 0
  };
  const vistos = {};
  const eventos = [];

  for (let i = 1; i < valores.length; i++) {
    const r = valores[i];
    const g = function (c) { return c >= 0 ? r[c] : ''; };

    const tipo = String(g(C.tipo)).trim().toLowerCase();
    if (!tipo) { stats.filas_vacias++; continue; }

    // Fecha real del evento: ts (epoch UTC del ESP32) > fecha_hora > recibido.
    const ts = etlNum_(g(C.ts));
    let fecha = null, estimada = 0;
    if (ts !== null && ts > 1.6e9) fecha = new Date(ts * 1000);
    if (!fecha) { fecha = etlParseFecha_(g(C.fh)); estimada = 1; }
    if (!fecha) fecha = etlParseFecha_(g(C.rec));
    if (!fecha) { stats.sin_fecha++; continue; }

    const prueba = etlNum_(g(C.pru)) === 1 ? 1 : 0;
    if (prueba && !cfg.INCLUIR_PRUEBAS) { stats.pruebas_excluidas++; continue; }

    const fechaTxt = etlFmt_(fecha, cfg.ZONA, 'yyyy-MM-dd');
    if (cfg.FECHA_INICIO_REAL && fechaTxt < cfg.FECHA_INICIO_REAL) { stats.antes_inicio++; continue; }

    const detalle = String(g(C.det)).trim();
    const retraso = etlNum_(g(C.ret));
    const valor = etlNum_(g(C.val));

    // Duplicados: mismo segundo + mismo contenido (reenvíos de la cola LittleFS).
    const clave = [Math.floor(fecha.getTime() / 1000), tipo, detalle, retraso, valor].join('|');
    if (vistos[clave]) { stats.duplicados++; continue; }
    vistos[clave] = true;
    if (estimada) stats.hora_estimada++;

    const hora = Number(etlFmt_(fecha, cfg.ZONA, 'H'));
    const minuto = Number(etlFmt_(fecha, cfg.ZONA, 'm'));
    const diaNum = Number(etlFmt_(fecha, cfg.ZONA, 'u')); // 1 = lunes … 7 = domingo
    const recibido = etlParseFecha_(g(C.rec));
    const latencia = recibido ? etlRedondear_((recibido.getTime() - fecha.getTime()) / 60000, 1) : null;

    eventos.push({
      fecha_hora: fecha,
      fecha: etlFechaLocal_(fechaTxt),
      fecha_txt: fechaTxt,
      hora: hora,
      minuto: minuto,
      hora_txt: etlFmt_(fecha, cfg.ZONA, 'HH:mm'),
      dia_num: diaNum,
      dia_semana: ETL_DIAS[diaNum - 1],
      es_fin_semana: diaNum >= 6 ? 1 : 0,
      tipo: tipo,
      categoria: etlCategoria_(tipo),
      detalle: detalle,
      retraso_min: retraso,
      valor: valor,
      temp_chip_c: etlNum_(g(C.temp)),
      prueba: prueba,
      hora_estimada: estimada,
      recibido: recibido,
      latencia_envio_min: latencia !== null && latencia < 0 ? 0 : latencia,
      // El latido horario trae la señal WiFi en el detalle: "-70 dBm".
      wifi_rssi: (function () { const m = detalle.match(/(-\d+)\s*dBm/i); return m ? Number(m[1]) : null; })()
    });
  }

  eventos.sort(function (a, b) { return a.fecha_hora - b.fecha_hora; });
  eventos.forEach(function (e, i) { e.id = i + 1; });
  return { eventos: eventos, stats: stats };
}

/** Agrupa los tipos de evento en categorías para filtrar en el dashboard. */
function etlCategoria_(tipo) {
  if (/^(toma|omitida|aviso_familiar|apertura_extra|desayuno|ayuno|recordatorio|alerta_sonora|posponer|dosis)/.test(tipo)) return 'medicacion';
  if (/^(agua|estir|sesion|pausa|escritorio)/.test(tipo)) return 'escritorio';
  if (/^simon/.test(tipo)) return 'juego';
  if (/^apertura/.test(tipo)) return 'tapa';
  if (/^(arranque|latido|desconex|ping|wifi|sistema|error)/.test(tipo)) return 'sistema';
  return 'otro';
}

/**
 * Una fila por día, desde el primer evento hasta hoy (los días sin eventos
 * también aparecen, marcados con sin_datos = 1).
 */
function etlResumenDiario_(eventos, cfg, ahora) {
  if (!eventos.length) return [];
  const porDia = {};
  eventos.forEach(function (e) { (porDia[e.fecha_txt] = porDia[e.fecha_txt] || []).push(e); });

  const hoy = etlFmt_(ahora, cfg.ZONA, 'yyyy-MM-dd');
  const minAhora = Number(etlFmt_(ahora, cfg.ZONA, 'H')) * 60 + Number(etlFmt_(ahora, cfg.ZONA, 'm'));
  const ultimo = eventos[eventos.length - 1].fecha_txt > hoy ? eventos[eventos.length - 1].fecha_txt : hoy;
  const filas = [];

  for (let f = eventos[0].fecha_txt; f <= ultimo; f = etlSumarDias_(f, 1)) {
    const ev = porDia[f] || [];
    const diaNum = etlDiaNum_(f);
    const finde = diaNum >= 6;
    const prog = finde ? cfg.HORA_TOMA_SD : cfg.HORA_TOMA_LV;
    const progMin = etlMinutos_(prog);
    const cuenta = function (re) { return ev.filter(function (e) { return re.test(e.tipo); }).length; };

    // --- Pastilla ---
    const toma = ev.filter(function (e) { return e.tipo === 'toma'; })[0];
    const omitida = cuenta(/^omitida$/) > 0;
    let estado, tomo, horaToma = '', retraso = null, nivel, nivelOrden;
    if (toma) {
      retraso = toma.retraso_min !== null ? toma.retraso_min : (toma.hora * 60 + toma.minuto - progMin);
      horaToma = toma.hora_txt;
      estado = retraso <= cfg.MIN_BUZZER ? 'a_tiempo' : 'tarde';
      tomo = 1;
      if (retraso <= 0) { nivel = 'antes de la alarma'; nivelOrden = 1; }
      else if (retraso < cfg.MIN_BUZZER) { nivel = 'LED'; nivelOrden = 2; }
      else if (retraso < cfg.MIN_AVISO) { nivel = 'buzzer'; nivelOrden = 3; }
      else { nivel = 'aviso familiar'; nivelOrden = 4; }
    } else if (omitida) {
      estado = 'omitida'; tomo = 0; nivel = 'omitida'; nivelOrden = 5;
    } else if (!ev.length) {
      estado = 'sin_datos'; tomo = null; nivel = ''; nivelOrden = null;
    } else if (f === hoy && minAhora < progMin + cfg.MIN_OMITIDA) {
      estado = 'pendiente'; tomo = null; nivel = ''; nivelOrden = null;
    } else {
      estado = 'sin_registro'; tomo = 0; nivel = 'sin registro'; nivelOrden = 6;
    }

    // --- Escritorio: emparejar inicio → fin/olvidada ---
    let minutosEsc = 0, inicio = null;
    ev.forEach(function (e) {
      if (e.tipo === 'sesion_inicio') inicio = e.fecha_hora;
      else if ((e.tipo === 'sesion_fin' || e.tipo === 'sesion_olvidada') && inicio) {
        minutosEsc += (e.fecha_hora - inicio) / 60000;
        inicio = null;
      }
    });

    // --- Comunicación: horas con al menos un evento (el latido garantiza 1/h si está encendido) ---
    const horas = {};
    ev.forEach(function (e) { horas[e.hora] = true; });
    const horasConSenal = Object.keys(horas).length;
    const horasPosibles = f < hoy ? 24 : (f === hoy ? Math.floor(minAhora / 60) + 1 : 0);
    const rssi = ev.map(function (e) { return e.wifi_rssi; }).filter(etlEsNum_);

    // --- Respuesta a recordatorios de escritorio ---
    const alertasEsc = cuenta(/^(agua|estir).*_alerta$/);
    const ignoradas = cuenta(/ignor/);

    const temps = ev.map(function (e) { return e.temp_chip_c; }).filter(etlEsNum_);
    const lats = ev.map(function (e) { return e.latencia_envio_min; }).filter(etlEsNum_);
    const simon = ev.filter(function (e) { return e.tipo === 'simon'; })
      .map(function (e) { return e.valor; }).filter(etlEsNum_);

    filas.push({
      fecha: etlFechaLocal_(f), fecha_txt: f, dia_num: diaNum, dia_semana: ETL_DIAS[diaNum - 1],
      es_fin_semana: finde ? 1 : 0, hora_programada: prog,
      estado_toma: estado, tomo: tomo, hora_toma: horaToma, retraso_min: retraso,
      nivel_recordatorio: nivel, nivel_orden: nivelOrden,
      avisos_familiares: cuenta(/^aviso_familiar/),
      posposiciones: cuenta(/^posponer/),
      aperturas_extra: cuenta(/^apertura_extra/),
      ayuno_cumplido: cuenta(/^ayuno_completo/) > 0 ? 1 : 0,
      ayuno_roto: cuenta(/^desayuno_temprano/) > 0 ? 1 : 0,
      sesiones: cuenta(/^sesion_inicio$/),
      minutos_escritorio: etlRedondear_(minutosEsc, 0),
      sesiones_olvidadas: cuenta(/^sesion_olvidada/),
      pausas: cuenta(/^pausa_inicio/),
      alertas_escritorio: alertasEsc,
      recordatorios_ignorados: ignoradas,
      tasa_respuesta_pct: alertasEsc ? etlRedondear_(100 * Math.max(alertasEsc - ignoradas, 0) / alertasEsc, 1) : null,
      agua_atendida: cuenta(/^agua_ok/),
      estiramientos: cuenta(/^estiramiento(?!.*ignor)/),
      partidas_simon: cuenta(/^simon_inicio$/),
      record_simon: simon.length ? Math.max.apply(null, simon) : null,
      reinicios: cuenta(/^arranque/),
      eventos_total: ev.length,
      sin_datos: ev.length ? 0 : 1,
      horas_con_senal: horasConSenal,
      disponibilidad_pct: horasPosibles ? etlRedondear_(100 * Math.min(horasConSenal, horasPosibles) / horasPosibles, 1) : null,
      wifi_rssi_media: rssi.length ? etlRedondear_(etlMedia_(rssi), 1) : null,
      temp_chip_media: temps.length ? etlRedondear_(etlMedia_(temps), 1) : null,
      temp_chip_max: temps.length ? Math.max.apply(null, temps) : null,
      latencia_media_min: lats.length ? etlRedondear_(etlMedia_(lats), 1) : null,
      latencia_max_min: lats.length ? Math.max.apply(null, lats) : null
    });
  }
  return filas;
}


/* ===========================================================================
 *  EDA AUTOMATIZADO + DETECCIÓN DE ANOMALÍAS
 * ======================================================================== */

/**
 * Construye el reporte EDA (formato largo: seccion | metrica | valor | detalle)
 * y la lista de anomalías.
 */
function etlEDA_(eventos, diario, st, cfg, ahora) {
  const R = [];
  const add = function (s, m, v, d) {
    // valor se guarda como texto para que la columna tenga un solo tipo en Looker Studio.
    R.push([R.length + 1, s, m, v === null || v === undefined ? '' : String(v), d || '']);
  };
  const pct = function (a, b) { return b ? etlRedondear_(100 * a / b, 1) : null; };
  const hoy = etlFmt_(ahora, cfg.ZONA, 'yyyy-MM-dd');

  // 1. Ejecución
  add('1. Ejecución', 'ultima_ejecucion', etlFmt_(ahora, cfg.ZONA, 'yyyy-MM-dd HH:mm'), cfg.ZONA);
  add('1. Ejecución', 'fecha_inicio_real', cfg.FECHA_INICIO_REAL || '(todo)', 'Filtro de ETL_CFG');

  // 2. Calidad de datos
  const S = '2. Calidad de datos';
  add(S, 'filas_crudas', st.filas_crudas, 'Filas en la hoja eventos');
  add(S, 'duplicados_eliminados', st.duplicados, 'Reenvíos de la cola del ESP32');
  add(S, 'pruebas_excluidas', st.pruebas_excluidas, 'prueba = 1');
  add(S, 'antes_de_inicio_real', st.antes_inicio, 'Fuera del período de análisis');
  add(S, 'filas_vacias_o_sin_fecha', st.filas_vacias + st.sin_fecha, 'Descartadas');
  add(S, 'hora_estimada', st.hora_estimada, 'Sin hora NTP: se usó fecha_hora / recibido');
  add(S, 'eventos_limpios', eventos.length, '');
  add(S, 'tasa_retencion_pct', pct(eventos.length, st.filas_crudas), 'eventos limpios / filas crudas');
  if (eventos.length) {
    add(S, 'primer_evento', etlFmt_(eventos[0].fecha_hora, cfg.ZONA, 'yyyy-MM-dd HH:mm'), '');
    add(S, 'ultimo_evento', etlFmt_(eventos[eventos.length - 1].fecha_hora, cfg.ZONA, 'yyyy-MM-dd HH:mm'), '');
  }
  const diasCon = diario.filter(function (d) { return !d.sin_datos; }).length;
  add(S, 'dias_con_datos', diasCon, '');
  add(S, 'dias_sin_datos', diario.length - diasCon, 'Posible dispositivo apagado o sin WiFi');

  // 3. Perfil de variables numéricas
  // retraso_min solo tiene sentido en las tomas; wifi_rssi solo en los latidos.
  const filtros = {
    retraso_min: function (e) { return e.tipo === 'toma'; },
    wifi_rssi: function (e) { return e.tipo === 'latido'; }
  };
  ['retraso_min', 'temp_chip_c', 'latencia_envio_min', 'wifi_rssi'].forEach(function (c) {
    const xs = eventos.filter(filtros[c] || function () { return true; }).map(function (e) { return e[c]; });
    const ok = xs.filter(etlEsNum_);
    const s = etlStats_(ok);
    add('3. Perfil de variables', c,
      ok.length ? s.media : null,
      'n=' + ok.length + ', nulos=' + (xs.length - ok.length) +
      (ok.length ? ', min=' + s.min + ', mediana=' + s.mediana + ', max=' + s.max + ', desv=' + s.desv : ''));
  });

  // 4. Distribución por tipo y categoría
  const porTipo = etlContar_(eventos, 'tipo');
  Object.keys(porTipo).sort(function (a, b) { return porTipo[b] - porTipo[a]; }).forEach(function (k) {
    add('4. Eventos por tipo', k, porTipo[k], pct(porTipo[k], eventos.length) + ' %');
  });
  const porCat = etlContar_(eventos, 'categoria');
  Object.keys(porCat).forEach(function (k) {
    add('4b. Eventos por categoría', k, porCat[k], pct(porCat[k], eventos.length) + ' %');
  });

  // 5. Pastilla (la pregunta principal)
  const P = '5. Pastilla';
  const evaluables = diario.filter(function (d) { return d.tomo === 0 || d.tomo === 1; });
  const tomados = evaluables.filter(function (d) { return d.tomo === 1; });
  const aTiempo = tomados.filter(function (d) { return d.estado_toma === 'a_tiempo'; });
  add(P, 'dias_evaluables', evaluables.length, 'Excluye sin_datos y pendiente');
  add(P, 'adherencia_pct', pct(tomados.length, evaluables.length), 'Días con toma / días evaluables');
  add(P, 'a_tiempo_pct', pct(aTiempo.length, evaluables.length), 'Toma antes de que sonara el buzzer');
  const retr = function (filtro) {
    return tomados.filter(filtro).map(function (d) { return d.retraso_min; }).filter(etlEsNum_);
  };
  const rAll = etlStats_(retr(function () { return true; }));
  const rLV = etlStats_(retr(function (d) { return !d.es_fin_semana; }));
  const rSD = etlStats_(retr(function (d) { return d.es_fin_semana; }));
  const desc = function (s) {
    return s.n ? 'n=' + s.n + ', mediana=' + s.mediana + ', desv=' + s.desv + ', p90=' + s.p90 + ', max=' + s.max : 'sin datos';
  };
  add(P, 'retraso_medio_min', rAll.n ? rAll.media : null, desc(rAll));
  add(P, 'retraso_medio_lunes_viernes', rLV.n ? rLV.media : null, desc(rLV));
  add(P, 'retraso_medio_fin_semana', rSD.n ? rSD.media : null, desc(rSD));
  const niveles = etlContar_(evaluables, 'nivel_recordatorio');
  ['antes de la alarma', 'LED', 'buzzer', 'aviso familiar', 'omitida', 'sin registro'].forEach(function (n) {
    add('5b. Nivel de recordatorio que funcionó', n, niveles[n] || 0, pct(niveles[n] || 0, evaluables.length) + ' %');
  });

  // 6. Por día de la semana
  ETL_DIAS.forEach(function (nombre, i) {
    const ds = evaluables.filter(function (d) { return d.dia_num === i + 1; });
    if (!ds.length) return;
    const t = ds.filter(function (d) { return d.tomo === 1; });
    const s = etlStats_(t.map(function (d) { return d.retraso_min; }).filter(etlEsNum_));
    add('6. Por día de la semana', nombre, pct(t.length, ds.length),
      'adherencia % · retraso medio=' + (s.n ? s.media : '-') + ' min · n=' + ds.length);
  });

  // 7. Actividad por hora
  const porHora = etlContar_(eventos, 'hora');
  for (let h = 0; h < 24; h++) if (porHora[h]) add('7. Eventos por hora', ('0' + h).slice(-2) + ':00', porHora[h], '');

  // 8. Escritorio
  const E = '8. Escritorio';
  const sum = function (k) { return diario.reduce(function (a, d) { return a + (Number(d[k]) || 0); }, 0); };
  const ses = sum('sesiones');
  add(E, 'sesiones', ses, '');
  add(E, 'minutos_por_sesion', ses ? etlRedondear_(sum('minutos_escritorio') / ses, 1) : null, '');
  add(E, 'agua_atendida', sum('agua_atendida'), 'Incluye agua voluntaria');
  add(E, 'estiramientos', sum('estiramientos'), '');
  const alertas = sum('alertas_escritorio'), ign = sum('recordatorios_ignorados');
  add(E, 'alertas_escritorio', alertas, 'agua_alerta + estirar_alerta');
  add(E, 'recordatorios_ignorados', ign, '');
  add(E, 'tasa_respuesta_pct', pct(Math.max(alertas - ign, 0), alertas), 'Alertas atendidas / alertas');
  add(E, 'sesiones_olvidadas', sum('sesiones_olvidadas'), '3 recordatorios ignorados seguidos');
  add(E, 'pausas', sum('pausas'), '');
  add(E, 'partidas_simon', sum('partidas_simon'), '');
  add(E, 'posposiciones_pastilla', sum('posposiciones'), 'BTN7 durante el recordatorio');

  // 8b. Comunicación ESP32 → nube
  const K = '8b. Comunicación';
  const disp = diario.map(function (d) { return d.disponibilidad_pct; }).filter(etlEsNum_);
  add(K, 'disponibilidad_media_pct', disp.length ? etlRedondear_(etlMedia_(disp), 1) : null,
    'Horas con señal / horas del día');
  const rs = etlStats_(eventos.map(function (e) { return e.wifi_rssi; }).filter(etlEsNum_));
  add(K, 'wifi_rssi_medio_dbm', rs.n ? rs.media : null, rs.n ? 'min=' + rs.min + ', max=' + rs.max + ' (> -67 bueno, < -80 débil)' : '');
  const lt = etlStats_(eventos.map(function (e) { return e.latencia_envio_min; }).filter(etlEsNum_));
  add(K, 'latencia_mediana_min', lt.n ? lt.mediana : null, lt.n ? 'p90=' + lt.p90 + ', max=' + lt.max : '');
  add(K, 'reinicios_esp32', sum('reinicios'), '');

  // 9. Anomalías
  const anomalias = etlAnomalias_(diario, rAll, cfg, hoy);
  const porAnom = etlContar_(anomalias, 'tipo_anomalia');
  add('9. Anomalías', 'total', anomalias.length, 'Detalle en la pestaña anomalias');
  Object.keys(porAnom).forEach(function (k) { add('9. Anomalías', k, porAnom[k], ''); });

  // 10. Hallazgos automáticos (texto para la presentación)
  const H = '10. Hallazgos';
  if (rLV.n && rSD.n) {
    const dif = etlRedondear_(rSD.media - rLV.media, 1);
    add(H, 'fin_semana_vs_semana', dif,
      dif > 0 ? 'En fin de semana la toma se atrasa ' + dif + ' min más que entre semana.'
        : 'En fin de semana la toma es ' + Math.abs(dif) + ' min más puntual que entre semana.');
  }
  const nivelTop = ['antes de la alarma', 'LED', 'buzzer', 'aviso familiar']
    .filter(function (n) { return niveles[n]; })
    .sort(function (a, b) { return niveles[b] - niveles[a]; })[0];
  if (nivelTop) add(H, 'recordatorio_mas_efectivo', nivelTop,
    'La mayoría de las tomas ocurre en la fase "' + nivelTop + '".');
  let peor = null;
  ETL_DIAS.forEach(function (nombre, i) {
    const ds = evaluables.filter(function (d) { return d.dia_num === i + 1; });
    if (ds.length < 2) return;
    const a = ds.filter(function (d) { return d.tomo === 1; }).length / ds.length;
    if (!peor || a < peor.a) peor = { n: nombre, a: a };
  });
  if (peor) add(H, 'dia_mas_dificil', peor.n, 'Adherencia ' + etlRedondear_(peor.a * 100, 0) + ' %');
  if (evaluables.length < 7) add(H, 'advertencia', 'pocos datos',
    'Con menos de 7 días evaluables las conclusiones son preliminares.');

  return { reporte: R, anomalias: anomalias };
}

/** Reglas de anomalía sobre el resumen diario. */
function etlAnomalias_(diario, rStats, cfg, hoy) {
  const A = [];
  const add = function (d, tipo, sev, txt, val) {
    A.push({ fecha: d.fecha, fecha_txt: d.fecha_txt, tipo_anomalia: tipo, severidad: sev, descripcion: txt, valor: val });
  };
  const limite = rStats.n >= cfg.MIN_MUESTRAS_ATIPICO ? rStats.media + 2 * rStats.desv : null;

  diario.forEach(function (d) {
    if (d.estado_toma === 'omitida') add(d, 'toma_omitida', 'alta', 'Dosis marcada como omitida', '');
    if (d.estado_toma === 'sin_registro' && d.fecha_txt < hoy)
      add(d, 'sin_toma', 'alta', 'Hubo actividad pero no se registró la toma', '');
    if (d.sin_datos && d.fecha_txt < hoy)
      add(d, 'sin_datos', 'media', 'Ningún evento ese día (¿apagado o sin WiFi?)', 0);
    if (limite !== null && etlEsNum_(d.retraso_min) && d.retraso_min > limite && d.retraso_min > cfg.MIN_BUZZER)
      add(d, 'retraso_atipico', 'media',
        'Retraso de ' + d.retraso_min + ' min (límite media+2σ = ' + etlRedondear_(limite, 1) + ')', d.retraso_min);
    if (d.avisos_familiares > 0) add(d, 'aviso_familiar', 'media', 'Se avisó al familiar', d.avisos_familiares);
    if (d.aperturas_extra > 0) add(d, 'apertura_extra', 'media', 'Tapa reabierta tras la toma (¿doble dosis?)', d.aperturas_extra);
    if (d.reinicios > cfg.REINICIOS_MAX) add(d, 'reinicios', 'baja', 'Reinicios del ESP32', d.reinicios);
    if (etlEsNum_(d.temp_chip_max) && d.temp_chip_max > cfg.TEMP_CHIP_MAX)
      add(d, 'temp_chip_alta', 'baja', 'Temperatura interna del chip elevada', d.temp_chip_max);
    if (etlEsNum_(d.wifi_rssi_media) && d.wifi_rssi_media < cfg.RSSI_MIN)
      add(d, 'wifi_debil', 'baja', 'Señal WiFi promedio débil (dBm)', d.wifi_rssi_media);
    if (!d.sin_datos && d.fecha_txt < hoy && etlEsNum_(d.disponibilidad_pct) && d.disponibilidad_pct < cfg.DISPONIBILIDAD_MIN)
      add(d, 'baja_disponibilidad', 'baja', 'Horas sin señal del dispositivo (%)', d.disponibilidad_pct);
    if (etlEsNum_(d.latencia_max_min) && d.latencia_max_min > cfg.LATENCIA_MAX_MIN)
      add(d, 'envio_tardio', 'baja', 'Eventos llegaron con mucho atraso (cola sin WiFi)', d.latencia_max_min);
  });
  return A;
}

/** Envía por Telegram solo las anomalías recientes que no se hayan enviado antes. */
function etlEnviarAnomalias_(anomalias, cfg, ahora) {
  const props = PropertiesService.getScriptProperties();
  let enviadas = [];
  try { enviadas = JSON.parse(props.getProperty('ETL_ANOM_ENVIADAS') || '[]'); } catch (e) { enviadas = []; }
  const desde = etlSumarDias_(etlFmt_(ahora, cfg.ZONA, 'yyyy-MM-dd'), -cfg.DIAS_ALERTA);

  const nuevas = anomalias.filter(function (a) {
    return a.fecha_txt >= desde && enviadas.indexOf(a.fecha_txt + '|' + a.tipo_anomalia) < 0;
  });
  if (!nuevas.length) return 0;

  const icono = { alta: '🔴', media: '🟠', baja: '⚪' };
  const texto = '📊 Pastillero – EDA diario\n' + nuevas.map(function (a) {
    return (icono[a.severidad] || '•') + ' ' + a.fecha_txt + ' · ' + a.descripcion +
      (a.valor !== '' && a.valor !== null ? ' (' + a.valor + ')' : '');
  }).join('\n');

  if (etlTelegram_(texto)) {
    enviadas = enviadas.concat(nuevas.map(function (a) { return a.fecha_txt + '|' + a.tipo_anomalia; })).slice(-300);
    props.setProperty('ETL_ANOM_ENVIADAS', JSON.stringify(enviadas));
    return nuevas.length;
  }
  return 0;
}

function etlTelegram_(texto) {
  const p = PropertiesService.getScriptProperties();
  const token = p.getProperty('TELEGRAM_TOKEN');
  const chat = p.getProperty('TELEGRAM_CHAT_ID');
  if (!token || !chat) { Logger.log('Telegram sin configurar; no se envían alertas.'); return false; }
  const r = UrlFetchApp.fetch('https://api.telegram.org/bot' + token + '/sendMessage', {
    method: 'post', payload: { chat_id: chat, text: texto }, muteHttpExceptions: true
  });
  if (r.getResponseCode() !== 200) { Logger.log('Telegram respondió %s: %s', r.getResponseCode(), r.getContentText()); return false; }
  return true;
}


/* ===========================================================================
 *  L — CARGA A SHEETS
 * ======================================================================== */

function etlEscribir_(ss, nombre, encabezados, filas, formatos) {
  const sh = ss.getSheetByName(nombre) || ss.insertSheet(nombre);
  sh.clearContents();
  const datos = [encabezados].concat(filas);
  if (sh.getMaxRows() < datos.length) sh.insertRowsAfter(sh.getMaxRows(), datos.length - sh.getMaxRows());
  if (sh.getMaxColumns() < encabezados.length) sh.insertColumnsAfter(sh.getMaxColumns(), encabezados.length - sh.getMaxColumns());
  // Formatos ANTES de escribir: así una columna en texto ('@') no convierte "2026-11-19 01:28" en fecha.
  Object.keys(formatos || {}).forEach(function (c) {
    const i = encabezados.indexOf(c);
    if (i >= 0 && filas.length) sh.getRange(2, i + 1, filas.length, 1).setNumberFormat(formatos[c]);
  });
  sh.getRange(1, 1, datos.length, encabezados.length).setValues(datos);
  sh.getRange(1, 1, 1, encabezados.length).setFontWeight('bold');
  sh.setFrozenRows(1);
}

/** Convierte un objeto a fila según el orden de columnas; null → celda vacía. */
function etlFila_(obj, cols) {
  return cols.map(function (c) { const v = obj[c]; return v === null || v === undefined ? '' : v; });
}


/* ===========================================================================
 *  UTILIDADES
 * ======================================================================== */

function etlFmt_(d, zona, patron) { return Utilities.formatDate(d, zona, patron); }

/** Número robusto: acepta 53.3, "53,3", "53.3", "" → null. */
function etlNum_(v) {
  if (typeof v === 'number') return isNaN(v) ? null : v;
  if (v === null || v === undefined) return null;
  const s = String(v).trim().replace(',', '.');
  if (s === '') return null;
  const n = Number(s);
  return isNaN(n) ? null : n;
}

function etlEsNum_(v) { return typeof v === 'number' && !isNaN(v); }

/** Fecha robusta: acepta Date de Sheets o texto "yyyy-MM-dd HH:mm[:ss]" (hora local). */
function etlParseFecha_(v) {
  if (v instanceof Date) return isNaN(v.getTime()) ? null : v;
  if (!v) return null;
  const m = String(v).trim().match(/^(\d{4})-(\d{1,2})-(\d{1,2})(?:[ T](\d{1,2}):(\d{2})(?::(\d{2}))?)?/);
  if (!m) return null;
  return new Date(+m[1], +m[2] - 1, +m[3], +(m[4] || 0), +(m[5] || 0), +(m[6] || 0));
}

/** "yyyy-MM-dd" → Date a medianoche local (para que Looker la lea como fecha). */
function etlFechaLocal_(txt) {
  const p = txt.split('-').map(Number);
  return new Date(p[0], p[1] - 1, p[2]);
}

function etlSumarDias_(txt, n) {
  const p = txt.split('-').map(Number);
  return new Date(Date.UTC(p[0], p[1] - 1, p[2] + n)).toISOString().slice(0, 10);
}

/** 1 = lunes … 7 = domingo, para una fecha "yyyy-MM-dd". */
function etlDiaNum_(txt) {
  const p = txt.split('-').map(Number);
  const d = new Date(Date.UTC(p[0], p[1] - 1, p[2])).getUTCDay();
  return d === 0 ? 7 : d;
}

function etlMinutos_(hhmm) { const p = hhmm.split(':').map(Number); return p[0] * 60 + p[1]; }

function etlRedondear_(x, dec) { const f = Math.pow(10, dec); return Math.round(x * f) / f; }

function etlMedia_(xs) { return xs.reduce(function (a, b) { return a + b; }, 0) / xs.length; }

function etlStats_(xs) {
  const n = xs.length;
  if (!n) return { n: 0 };
  const s = xs.slice().sort(function (a, b) { return a - b; });
  const media = etlMedia_(s);
  const q = function (p) {
    const i = (n - 1) * p, lo = Math.floor(i), hi = Math.ceil(i);
    return s[lo] + (s[hi] - s[lo]) * (i - lo);
  };
  const desv = n > 1 ? Math.sqrt(s.reduce(function (a, x) { return a + (x - media) * (x - media); }, 0) / (n - 1)) : 0;
  return {
    n: n, media: etlRedondear_(media, 1), mediana: etlRedondear_(q(0.5), 1),
    desv: etlRedondear_(desv, 1), p90: etlRedondear_(q(0.9), 1), min: s[0], max: s[n - 1]
  };
}

function etlContar_(arr, campo) {
  const c = {};
  arr.forEach(function (o) { const k = o[campo]; if (k === '' || k === null || k === undefined) return; c[k] = (c[k] || 0) + 1; });
  return c;
}
