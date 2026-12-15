# Schnusky Perfect Pitch — Especificación

Plugin nativo de OBS Studio que lleva la voz cantada a la nota correcta en tiempo real. A diferencia de Natural Pitch, que mueve la voz una cantidad fija, Perfect Pitch la mueve **lo justo para caer en la nota de la escala**, y esa cantidad cambia en cada momento.

La meta principal **no es sonar natural**: es el efecto de afinación dura ("hard snap") de finales de los 90, con la voz saltando en escalones entre notas. La corrección suave existe, pero es secundaria.

---

## 1. Principios

1. **Voz humana monofónica únicamente.** No se procesa música ni coros.
2. **El efecto es el producto.** Con velocidad de corrección 0, la voz salta de nota en nota sin deslizarse; ese escalón es intencional.
3. **Imitar la época, no copiar a nadie.** El modo retro reconstruye las características audibles de la afinación dura de 1998 (sin corrección de formantes, escala fija, escalones marcados) con técnicas de DSP de libro de texto. Ningún nombre, preset ni texto menciona marcas registradas ("Auto-Tune") ni canciones o artistas.
4. **La latencia es una característica del producto.** Cada motor declara su latencia y la muestra en la interfaz.
5. **Nada bloqueante en el callback de audio.** Sin asignaciones de memoria, sin E/S de disco, sin mutex dentro de `filter_audio`.
6. **Sin GPU, sin IA, sin internet.**
7. **Reutilizar Natural Pitch.** YIN, el detector de sonoridad, PSOLA, los parámetros suavizados, el editor y la infraestructura de CI vienen de `schnusky-natural-pitch`.

---

## 2. Objetivos técnicos

| Característica | Objetivo |
|---|---|
| Lenguaje | C++20 |
| Plataformas | Windows, macOS, Linux |
| Frecuencia de muestreo | 44.1 kHz y 48 kHz (leída del audio de OBS, nunca fija) |
| Canales | Entrada mono o estéreo → procesamiento en mono → salida duplicada |
| Rango de F0 | 70–1000 Hz por defecto, configurable |
| Latencia, motor Retro | ≤ 30 ms máxima |
| Latencia, motor Moderno (PSOLA) | ≤ 30 ms (≈ 19 ms como Natural Pitch) |
| Corrección máxima | ±1 semitono con escalas diatónicas; ±0.5 st con la cromática |
| Memoria | Preasignada en `create` / `update`, nunca en `filter_audio` |
| Licencia | MIT |

### 2.1 Latencia y lip sync

Igual que en Natural Pitch: OBS no permite que un filtro de audio informe su latencia, así que el plugin la muestra en sus propiedades y la documentación explica cómo compensarla con *Sync Offset*.

El motor Retro tiene **latencia variable**: el puntero de lectura se mueve entre dos márgenes (ver Hito 1). La interfaz muestra la latencia **máxima**, que es la que importa para compensar.

---

## 3. Hitos

### Hito 1 — Motor Retro con escala fija

El efecto completo con la tonalidad y la escala elegidas en las propiedades.

**Cadena:**

```
Entrada → Downmix mono → Ring buffer
       → YIN (historial) + Detector de sonoridad
       → Cuantizador de notas (con histéresis) → Ratio deseado
       → Suavizado por Retune Speed
       → Remuestreador con salto de ciclos → Upmix → Salida
```

**Componentes:**

| Componente | Implementación |
|---|---|
| Detector de F0 | YIN de Natural Pitch sobre el historial (ventana ≥ 2 periodos del F0 mínimo), con su seguimiento de octava |
| Sonoridad | `VoicingDetector` de Natural Pitch: solo se corrigen vocales y nasales; fricativas, oclusivas, respiraciones y silencio pasan con ratio 1 |
| Cuantizador | Frecuencia → nota MIDI continua (`69 + 12·log2(f/440)`) → nota permitida más cercana → Hz |
| Histéresis | Cambiar de nota objetivo solo si la nueva está más cerca por al menos *Parpadeo* cents. 0 = parpadeo libre entre notas vecinas (parte del sonido retro) |
| Retune Speed | Suavizado exponencial por muestra del ratio: `α = 1 − exp(−1 / (ms · fs / 1000))`; 0 ms = α 1, salto instantáneo |
| Remuestreador | Lectura del ring buffer a velocidad `ratio` con interpolación cúbica; salto de ±T0 con crossfade cuando el puntero sale de sus márgenes |

**Remuestreador con salto de ciclos (detalle):**

- El puntero de lectura avanza `ratio` muestras por muestra de salida. Al subir el tono se acerca al de escritura; al bajar se aleja.
- Si la distancia cae bajo `MARGEN_MIN` se retrocede un periodo T0; si pasa de `MARGEN_MAX` se avanza T0. Así los ciclos quedan en fase y la duración no cambia.
- `MARGEN_MIN` = largo del crossfade + soporte de interpolación (≈ 2–3 ms). `MARGEN_MAX` = `MARGEN_MIN` + periodo del F0 mínimo + holgura para el bloque de OBS. Con 70 Hz, ≈ 20 ms de latencia máxima.
- El salto se busca cerca de ±T0 en el punto de mayor similitud (correlación local en ±10 % de T0), y el crossfade dura alrededor de un periodo (o, como mínimo, 5 ms).
- **El control de márgenes corre siempre**, no solo en tramos sonoros: si el suavizado sigue con ratio ≠ 1 al entrar a una consonante, el puntero no debe desbordarse. En tramos no sonoros el salto es de un tramo fijo de 10 ms con crossfade.
- Como el puntero es continuo, un cambio instantáneo de ratio (Retune 0) no produce clics. Los formantes se mueven junto con el tono: con correcciones de menos de un semitono, eso da el color "procesado" de época, no una voz de ardilla.

**Escalas:**

- Tonalidad: Do a Si.
- Escala: Mayor, Menor natural, Menor armónica, Pentatónica mayor, Pentatónica menor, Cromática, Personalizada.
- Personalizada: 12 casillas, una por nota.

**Implementación (2026-12-15):**

- YIN y `VoicingDetector` copiados de Natural Pitch con el espacio de nombres `spp` (dos plugins cargados en el mismo OBS no deben compartir símbolos).
- **Márgenes** (con F0 mínimo de 70 Hz a 48 kHz): `MARGEN_MIN` = 3 + 0.45 × fundido máximo = 312 muestras; `MARGEN_MAX` = `MARGEN_MIN` + 1.1 × periodo más largo + 2 = 1069. Durante un fundido no empieza otro salto y la corriente que se desvanece sigue moviéndose al ratio, de ahí el 0.45 (ratio hasta 1.414) y el 0.3 de holgura arriba (ratio desde 0.707). **Latencia máxima: 1276 muestras = 26.6 ms**, la que muestran las propiedades.
- **Salto:** largo en [0.9 T, 1.1 T], el de mayor correlación normalizada del último periodo antes de ambos puntos (el pasado siempre está en el anillo); fundido Hann de un periodo (mínimo 5 ms). En tramos sordos, 10 ms con fundido de 5 ms.
- **Tono en la posición de lectura:** cada estimación de YIN se guarda con la muestra del centro de lo que analizó (1.5 periodos máximos menos medio periodo detrás de la más nueva) y el tono de la muestra que se está leyendo se interpola entre las dos estimaciones que la rodean. Así el puntero, que se mueve entre 6 y 22 ms atrás, usa el tono de su propia muestra.
- **Cuantización por muestra** sobre ese tono interpolado, con histéresis. Corrección limitada a ±6 st (el hueco más grande de una escala personalizada de una nota).
- **Retune 0** usa un suavizado mínimo de 1.5 ms: las estimaciones llegan cada ~5 ms y un escalón tan corto suena a cremallera; 1.5 ms sigue siendo un salto instantáneo al oído.
- **Guarda de octava:** un salto de más de 9 st tiene que repetirse en 3 estimaciones (~15 ms) antes de creerlo; mientras, se mantiene el tono anterior. Tras ~100 ms sordos se olvida.
- **Mezcla:** la voz seca sale del centro del rango de márgenes; los valores intermedios suenan doblados (documentado en la ayuda).
- **Presets:** solo *Retro 1998* (Retune 0, Parpadeo 10, Mezcla 100) y *Personalizado*; *Hard Snap* y *Suave* llegan con el motor Moderno. Los presets no tocan la tonalidad ni la escala.
- Medido con `dsp-tests` (48 kHz): La3 +40 cents sostenido → 0.0 cents de La3, 9 empalmes en 2 s; glissando Sol3 → Mi4 en 4 s → 98 % de las estimaciones a menos de 15 cents de una nota de Do mayor (la entrada, 16 %); paso máximo entre muestras 0.95× el de la entrada (sin clics); tono que se mueve ±2.8 st alrededor de 150 Hz → mediana de 26 a 2.9 cents de una nota (cromática); ruido blanco → idéntico a la entrada retrasada (−200 dB), sin empalmes; escala de una sola nota (La) con Mi3 → +5.00 st.
- Voz hablada real (~98 Hz, 20 s, Do mayor): mediana de 48 a 16 cents de la nota más cercana. El habla cambia de tono más rápido que una ventana de YIN y la medición promedia los escalones; la evaluación que cuenta es con voz cantada.

**Criterio de salida:**

- Un glissando sintético lento sale como escalera limpia, sin clics en los saltos.
- Una nota sostenida a +40 cents queda a menos de 5 cents de la nota con Retune 0.
- Las consonantes salen intactas (comparadas contra la entrada alineada).
- Latencia máxima ≤ 30 ms medida, visible en las propiedades.
- Preset *Retro 1998* aprobado de oído con la voz real del usuario cantando (no con voces TTS).

**Este hito ya es publicable como v0.1.**

---

### Hito 2 — Motor Moderno (PSOLA con formantes)

El mismo cuantizador con PSOLA como motor, conservando los formantes.

- PSOLA de Natural Pitch con **ratio variable por grano** (`objetivo / F0 detectado`) en lugar del macro *Depth*.
- Con Retune 0, el cambio de ratio cae en la frontera de un grano, nunca a mitad, para evitar clics.
- Formantes preservados de forma natural (propiedad de PSOLA).
- *Advanced* → **Motor**: Retro (remuestreo) o Moderno (PSOLA). El cambio en vivo usa el fundido de 10 ms de salida y 10 ms de entrada de Natural Pitch.
- **Tolerancia** (cents): zona muerta alrededor de la nota donde no se corrige; útil para la corrección suave.
- **Vibrato** (0–100 %): con la curva de F0 separada en centro y desviación, se corrige el centro; 0 % aplana el vibrato (efecto duro) y 100 % lo conserva.

**Criterio de salida:**

- Mismas pruebas del Hito 1 con el motor Moderno.
- Formantes F1 y F2 se mueven menos de 4 % en vocal sintética con ±1 st de corrección.
- Preset *Hard Snap* (Moderno, Retune 0) y preset *Suave* (Moderno, Retune 80 ms, Vibrato 100 %).

---

### Hito 3 — Color de época y editor

**Color de época (solo en el preset Retro 1998, ajustable en Advanced):**

- Rolloff suave de agudos estilo estudio de 44.1 kHz (paso bajo de ~16 kHz).
- Saturación ligera con el saturador de Natural Pitch.

**Editor visual (Qt6, reutiliza el de Natural Pitch):**

- **Afinador:** nota detectada y desviación en cents, en vivo.
- **Vista de notas:** curva de F0 de entrada (punteada) contra la corregida, sobre las líneas de la escala activa, ~5 s de historia. Los datos salen de `SampleTap` / `telemetry-buffer.hpp`.
- Teclado de 12 notas para editar la escala personalizada.

**Atajos de OBS:** siguiente o anterior tonalidad, cambio de escala y bypass, para usarlos en vivo durante una canción.

**Criterio de salida:**

- El editor no agrega trabajo al callback de audio con la ventana cerrada.
- Los atajos cambian la tonalidad sin clics (con el fundido del cuantizador).

---

### Futuro — MIDI y otras fuentes de notas

Fuera de los hitos actuales; se documenta para no cerrarle la puerta en el diseño.

| Fuente | Qué aporta |
|---|---|
| MIDI de tonalidades | Eventos de armadura (`FF 59`) para modulaciones: la escala cambia por sección |
| MIDI de melodía | Nota exacta en cada instante; ya no hay redondeo |
| Sincronía | Posición de una fuente multimedia de OBS (`obs_source_media_get_time`): pausa y saltos se siguen solos |
| Fraseo | Ventana de ±150 ms alrededor del tiempo del MIDI y plegado de octava |
| Archivos `.kar` | Karaoke en MIDI con melodía y letra |
| Detección automática de tonalidad | Histograma de croma sobre una ventana larga |

Orden de prioridad cuando exista: **melodía del MIDI → tonalidad del MIDI → escala de las propiedades**.

**Decisión de diseño desde el Hito 1:** el cuantizador recibe la escala por una interfaz (`NoteSource`) y no directamente de las propiedades, para que el MIDI se conecte después sin tocar los motores.

---

## 4. Interfaz

### 4.1 Controles principales

| Control | Rango | Por defecto | Qué hace |
|---|---|---|---|
| **Preset** | Retro 1998 / Hard Snap / Suave | Retro 1998 | Carga una combinación de valores |
| **Tonalidad** | Do–Si | Do | Nota base de la escala |
| **Escala** | ver Hito 1 | Mayor | Notas permitidas |
| **Retune Speed** | 0–400 ms | 0 ms | 0 = salto instantáneo |
| **Parpadeo** | 0–50 cents | 10 cents | Histéresis entre notas vecinas |
| **Mezcla** | 0–100 % | 100 % | Seco contra corregido (alineados) |
| **Latencia** | solo lectura | — | ms máximos del motor actual |

### 4.2 Advanced DSP (colapsado)

- F0 mínimo y máximo
- Motor: Retro / Moderno (desde el Hito 2)
- Tolerancia y Vibrato (desde el Hito 2)
- Color de época (desde el Hito 3)
- Bypass por etapa (para depuración)

### 4.3 Presets

| Preset | Motor | Retune | Parpadeo | Vibrato | Color de época |
|---|---|---|---|---|---|
| Retro 1998 | Retro | 0 ms | 10 cents | 0 % | Sí |
| Hard Snap | Moderno | 0 ms | 5 cents | 0 % | No |
| Suave | Moderno | 80 ms | 20 cents | 100 % | No |

---

## 5. Integración con OBS

- Tipo: `OBS_SOURCE_TYPE_FILTER` con `OBS_SOURCE_AUDIO`; id `schnusky_perfect_pitch_filter`.
- Procesamiento en `filter_audio`, con ring buffer interno; el tamaño del bloque de OBS no afecta al motor.
- `update` recalcula escalas y márgenes y preasigna buffers; `filter_audio` solo lee parámetros atómicos.
- Reset de estado al cambiar la frecuencia de muestreo o el motor.

---

## 6. Estructura del repositorio

```
schnusky-perfect-pitch/
├── CMakeLists.txt
├── LICENSE
├── README.md
├── src/
│   ├── plugin-main.cpp
│   ├── perfect-pitch-filter.cpp
│   ├── filter-settings.cpp
│   ├── audio/
│   │   ├── pitch-detector-yin.cpp     # de Natural Pitch
│   │   ├── voicing-detector.cpp       # de Natural Pitch
│   │   ├── psola-shifter.cpp          # de Natural Pitch, ratio por grano (Hito 2)
│   │   ├── smoothed-param.hpp         # de Natural Pitch
│   │   ├── biquad.hpp                 # de Natural Pitch
│   │   ├── saturator.cpp              # de Natural Pitch (Hito 3)
│   │   ├── note-source.hpp            # interfaz de fuentes de notas
│   │   ├── note-quantizer.cpp         # nuevo
│   │   ├── retro-shifter.cpp          # nuevo: remuestreo con salto de ciclos
│   │   └── correction-engine.cpp      # nuevo: orquesta detección, cuantizador y motor
│   └── ui/editor/                     # de Natural Pitch (Hito 3)
├── tests/
│   ├── dsp/
│   └── audio-samples/
├── tools/
│   └── offline-render/                # WAV → WAV + error en cents antes/después
└── docs/
    └── specs.md
```

El código de Natural Pitch se **copia**, no se comparte. Si los dos plugins divergen poco con el tiempo, se evalúa extraer una biblioteca común.

---

## 7. Pruebas

| Tipo | Qué valida |
|---|---|
| Cuantizador | Cada escala y tonalidad; histéresis en la frontera entre notas |
| Señales sintéticas | Glissando lento → escalera; nota desafinada fija → nota exacta; tono con vibrato de 5 Hz → plano (Vibrato 0 %) o conservado (100 %) |
| Empalmes | Sin clics: energía de alta frecuencia en los saltos comparada con la señal |
| `offline-render` | Imprime el error en cents contra la nota más cercana, antes y después |
| Latencia | Impulso → posición en la salida, máxima por motor |
| Tiempo real | Ninguna asignación ni bloqueo dentro de `filter_audio` |
| Escucha | Con la voz real del usuario cantando; las voces TTS no cantan y engañan |

---

## 8. Fuera de alcance (por ahora)

- MIDI y cualquier fuente de notas que no sea la escala de las propiedades (ver *Futuro*).
- Armonías o voces adicionales.
- Voces polifónicas, música, coros.
- Modelos de IA o procesamiento en GPU.

---

## 9. Riesgos

| Riesgo | Mitigación |
|---|---|
| Error de octava en YIN → con salto instantáneo suena a graznido | Seguimiento de octava de Natural Pitch; ante duda se mantiene la nota anterior |
| Cantar a más de medio tono lleva a la nota vecina | Es el comportamiento esperado sin MIDI; documentarlo |
| Parpadeo entre dos notas | Control *Parpadeo* (histéresis) |
| Clics en los saltos de ciclo | Búsqueda del punto de mayor similitud y crossfade de un periodo |
| Latencia variable del motor Retro | Mostrar la máxima; los márgenes la acotan |
| Desborde del puntero en consonantes | Control de márgenes siempre activo |
