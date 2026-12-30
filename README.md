# Schnusky FX Engine

**SchnuskySoft — Independent Software Lab**

*English below.*

Plugin nativo para OBS Studio que ejecuta efectos multipase empaquetados como *packs*. Un pack es una carpeta con un `pack.json` y sus `.effect`; el plugin genera la interfaz, encadena los pases y **recarga en caliente** al guardar cambios. Agregar un efecto nuevo no requiere recompilar.

Incluye siete packs, seis para filtros y uno para transiciones de escena:

- **Schnusky Optical Bokeh**: simulador de lente con diafragma de N hojas, curvatura, swirl tipo Petzval, cat's eye, anamórfico, espejo catadióptrico, aberración esférica, anillos de cebolla, aberración cromática y aperturas PNG. Trae 8 presets.
- **Tele de tubo**: cinescopio con rejilla de apertura, pantalla cilíndrica, hilos tensores y líneas que engordan con el brillo. Trae 7 presets: tres Trinitron, monitor de estudio, tele de los 60 y fósforo verde o ámbar. Se enciende y se apaga con un atajo.
- **Lluvia digital**: columnas de caracteres que caen, con los estilos de las películas (1999 y 2003) o uno libre. También puede revelar la imagen y, con un mapa de profundidad, pasar por detrás de lo que está delante. Trae 6 presets.
- **Títulos voladores**: tu texto llega desde el espacio y se va dejando una estela de luz hacia la cámara, como en los créditos de las películas de superhéroes de los 70. Hace créditos iniciales, finales y escudos de colores, y se dispara con un atajo. Trae 6 presets.
- **Suelo mojado**: la imagen se refleja en un piso mojado en perspectiva, con charcos nítidos, asfalto húmedo que estira las luces, ondas y gotas. El piso puede ser asfalto, el de tu imagen o transparente. Trae 7 presets.
- **Emblema giratorio** (transición): la escena gira cada vez más rápido, cambia a la nueva en pleno giro y frena, mientras una silueta se acerca a la cámara, como en las series de superhéroes de los 60. La silueta es un murciélago, una estrella o tu PNG. Trae 4 presets.
- **Halación de película**: pack de ejemplo corto, para usarlo como plantilla.

<img src="docs/obs-capture.png" alt="Captura de OBS: a la izquierda, puntos de luz convertidos en discos de bokeh de 9 hojas; a la derecha, halación roja alrededor de las luces y del texto" width="900">

*Captura de OBS Studio 33: Optical Bokeh con los valores por defecto (izquierda) y Halación de película (derecha).*

![Presets de Optical Bokeh](docs/preview.png)

*Esta segunda imagen sale de `scripts/simulate_bokeh.py`, una réplica en NumPy de los shaders. No es una captura de OBS.*

**Estado:** versión 0.6.1, compilada para OBS 33 y probada en Windows. Los paquetes de macOS y Ubuntu salen del mismo código, sin pruebas en esas plataformas.

---

## Instalación

Descarga el paquete de tu sistema desde **Actions** (artefactos de cada build) o desde **Releases**.

| SO | Paquete | Dónde va |
|---|---|---|
| Windows | `schnusky-fx-<versión>-windows-x64.zip` | Descomprime en `C:\ProgramData\obs-studio\plugins\`. Debe quedar `…\plugins\schnusky-fx\schnusky-fx.dll` junto a `…\plugins\schnusky-fx\data\` |
| macOS | `.pkg` o `.tar.xz` universal | El `.pkg` lo instala solo |
| Ubuntu 26.04 | `.deb` o `.tar.xz` | `sudo apt install ./schnusky-fx-*.deb` |

En Windows, `C:\ProgramData\obs-studio\plugins` normalmente no requiere permisos de administrador.

Después, en OBS:

- **Efectos:** **Filtros → + → Schnusky FX** en cualquier fuente.
- **Transiciones:** **Transiciones de escena → + → Schnusky FX**, y la duración que quieras. También sirve para mostrar u ocultar una fuente (clic derecho en ella → *Transición al mostrar*). La vista previa de sus propiedades corre en bucle, así que ves cada ajuste al moverlo.

### Packs del usuario

Copia las carpetas de tus packs aquí (el filtro muestra la ruta exacta):

- Windows: `%APPDATA%\obs-studio\plugin_config\schnusky-fx\packs\`
- macOS: `~/Library/Application Support/obs-studio/plugin_config/schnusky-fx/packs/`
- Linux: `~/.config/obs-studio/plugin_config/schnusky-fx/packs/`

Luego pulsa **Recargar packs**. Si un pack del usuario tiene el mismo `id` que uno incluido, lo reemplaza.

### Resolución de proceso

Con una fuente muy grande, por ejemplo una imagen de 6K reducida en la escena, el efecto trabaja al tamaño completo de la fuente y puede bajar los cuadros por segundo de todo OBS. **Resolución de proceso** (Original, 2160p, 1440p, 1080p o 720p) limita el lado corto al que trabajan los pases. La fuente se reduce a mitades, promediando, y el resultado se estira de vuelta a su tamaño. En una prueba con una imagen de 6K y Optical Bokeh, OBS pasó de 18 fps con cuadros saltados a 30 fps estables con 1080p.

### Video con su profundidad al lado

*Desde la versión 0.6.0.* El bokeh y la lluvia digital pueden usar la profundidad de un **video** sin calcular nada en vivo: el mapa va dentro del mismo archivo, junto a la imagen, así que nunca se desfasan.

1. Prepara el video con [`depth_video.py`](https://github.com/hjmeneses/schnusky-depth/blob/main/tools/depth_video.py), de Schnusky Depth. Calcula el mapa una sola vez y entrega un video del doble de ancho: la imagen a la izquierda y el mapa en gris a la derecha (blanco = cerca).
2. Agrégalo en OBS como fuente multimedia y ponle el filtro Schnusky FX.
3. En **Profundidad en el video** elige **A la derecha de la imagen**. La fuente vuelve a su ancho normal y el efecto recibe el mapa. También sirve con el mapa debajo.
4. Ajusta el efecto: en el bokeh, *Distancia de enfoque*; en la lluvia, *Lluvia de los estilos de película* o las capas delantera y trasera.

El ajuste es del motor, no del pack: cualquier pack con el parámetro `depth_map` recibe el mapa sin cambios. En una GTX 1650 Ti, el video doble de 1080p cuesta 1.1 ms más por cuadro que uno normal en 8 bits, y 3.5 ms más en 10 bits. Si apagas el filtro, OBS muestra las dos mitades.

---

## Compilación (CI)

El proyecto está basado en [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate). GitHub Actions compila los binarios, así que no necesitas un toolchain en tu máquina.

| Evento | Resultado |
|---|---|
| Push a `main` | Revisión de formato y build empaquetado para Windows x64, macOS universal y Ubuntu 26.04. Los paquetes quedan como artefactos del run. |
| Pull request | Build sin empaquetar, para comprobar que compila. |
| Tag `X.Y.Z` (o `X.Y.Z-beta1`, `-rc1`) | Build `Release` y un **release publicado** con los paquetes adjuntos, la lista de cambios y las sumas de verificación. |
| Actions → *Dispatch* → `build` | Build manual. |

Para publicar una versión, sube el número en `buildspec.json` (`"version"`) y haz el tag:

```bash
git tag 0.1.0 && git push origin 0.1.0
```

El build usa *warnings as errors*. Antes de hacer push, formatea con **clang-format 19** (`build-aux/run-clang-format`) y **gersemi** (`build-aux/run-gersemi`), o el job *Check Formatting* falla.

### Build local (opcional)

```bash
# Ubuntu (apt install libobs-dev cmake ninja-build build-essential)
cmake --preset ubuntu-x86_64 -DBUILD_PACK_LINT=ON
cmake --build --preset ubuntu-x86_64

# Windows (Visual Studio 2022): descarga las dependencias de OBS solo
cmake --preset windows-x64
cmake --build --preset windows-x64 --config RelWithDebInfo
```

`-DBUILD_PACK_LINT=ON` genera `fx-pack-lint`, que valida un pack sin abrir OBS:

```bash
./build_x86_64/fx-pack-lint data/packs/optical-bokeh
```

---

## Formato de pack

```
mi-efecto/
├── pack.json
├── paso1.effect
├── paso2.effect
└── texturas/…        (opcional)
```

### `pack.json`

```jsonc
{
  "id": "mi-efecto",                       // único; se usa en las claves de settings
  "name": { "es-MX": "Mi efecto", "en-US": "My effect" },  // o un string simple
  "version": "1.0.0",
  "author": "Yo",
  "description": "…",

  "params": [
    { "id": "radio", "type": "float", "min": 0, "max": 10, "step": 0.1, "default": 2,
      "label": "Radio", "group": "Forma", "tooltip": "…", "suffix": " px" }
  ],

  "passes": [
    { "effect": "paso1.effect", "output": "blur", "scale": 0.5, "format": "rgba16f",
      "inputs": { "image": "source" } },
    { "effect": "paso2.effect", "inputs": { "image": "source", "blur": "blur" } }
  ],

  "presets": [
    { "name": "Suave", "values": { "radio": 1.5 } }
  ]
}
```

**Tipo de pack:** `"type"` es `"filter"` (el default) o `"transition"`. Cada uno aparece solo en su lista: los filtros en *Filtros* y las transiciones en *Transiciones de escena*. Los de transición se explican [más abajo](#packs-de-transición).

**Tipos de parámetro** (el `id` es el nombre del `uniform` en el `.effect`):

| type | UI en OBS | uniform |
|---|---|---|
| `float` | slider | `float` |
| `int` | slider entero | `float` o `int` (el motor detecta cuál) |
| `bool` | checkbox | `float` (0/1) o `bool` |
| `switch` | checkbox con atajo de teclado; solo el primero de cada pack tiene atajo | `float` (0/1), más `<id>_time` y `<id>_before` |
| `list` | combo; `options: [{label, value}]` | `float` o `int` |
| `color` | selector con alfa; `"#RRGGBB"` o `"#AARRGGBB"` | `float4` o `float3` |
| `source` | lista de fuentes y escenas de OBS | `texture2d` |
| `image` | selector de archivo; la ruta puede ser relativa al pack | `texture2d` |

Cualquier texto (`name`, `label`, `group`, `tooltip`, `description`, `options[].label`, `presets[].name`) acepta un string o un objeto por idioma. Si falta el idioma de OBS, el motor usa el mismo idioma de otra región, luego `en-US` y al final el primero que encuentre.

Un `switch` admite además `hotkey` (el texto del atajo) y `settle`: los segundos que, ya apagado, tarda el motor en dejar de dibujar los pases anteriores al último. El atajo aparece en la fuente que tiene el filtro, y el estado se guarda con la colección.

**Pases:**

- Cada pase dibuja a una textura llamada `output`. El **último** pase dibuja directamente en la salida del filtro, así que su `output` y `scale` se ignoran.
- `inputs` asocia cada `uniform texture2d` con `"source"` (la fuente sin procesar, a la resolución de proceso), `"source_full"` (la fuente a su tamaño original, para leerla con una huella propia) o con el `output` de un pase anterior. Si lo omites, `image` recibe el pase anterior. OBS admite 8 texturas por pase, contando los parámetros de fuente e imagen que lea.
- `"prev:<output>"` en `inputs` da lo que ese pase dibujó en el cuadro anterior, aunque sea el mismo pase o uno posterior (el último no se puede leer). Sirve para estelas y persistencia. No existe en el primer cuadro ni al volver después de 10 segundos sin dibujarse, porque el motor suelta la memoria: revisa `<tex>_valid`.
- `scale`: de 0.05 a 4, relativo al tamaño de la fuente.
- `format`: `rgba16f` (el default, admite valores mayores a 1), `rgba32f`, `rgba8` o `r16f`.
- `technique`: por defecto `Draw`.

### Uniforms automáticos

El motor llena estos uniforms si el `.effect` los declara:

| uniform | valor |
|---|---|
| `uv_size`, `uv_pixel_interval` | tamaño del pase actual y su inverso |
| `source_size` | tamaño de la fuente original |
| `elapsed_time` | segundos desde que se creó el filtro |
| `frame_time` | segundos desde el cuadro anterior |
| `transition_time` | en una transición, el avance de 0 a 1 |
| `<switch>_time`, `<switch>_before` | segundos desde que cambió el interruptor, y los que duró el estado anterior |
| `<tex>_texel`, `<tex>_size` | para cada textura enlazada (entradas y parámetros `source`/`image`) |
| `<tex>_valid` | `1.0` si la textura opcional existe y `0.0` si no |

### Packs de transición

Con `"type": "transition"`, los pases leen `"source_a"` (la escena que se va) y `"source_b"` (la que llega) en lugar de `"source"`. Si el primer pase no declara `inputs`, recibe las dos con esos mismos nombres. Este pack completo funde una escena con otra:

```jsonc
// pack.json
{ "id": "mi-fundido", "type": "transition", "name": "Mi fundido",
  "passes": [ { "effect": "fundido.effect" } ] }
```

```hlsl
// en fundido.effect
uniform texture2d source_a;
uniform texture2d source_b;
uniform float transition_time;
// …
return lerp(source_a.Sample(s, uv), source_b.Sample(s, uv), transition_time);
```

- En `transition_time` 0 dibuja exactamente la escena A y en 1 la B, o se notará un salto al empezar y al terminar.
- `elapsed_time` empieza en 0 con cada transición, y `"prev:<output>"` no conserva nada de la anterior.
- Al mostrar u ocultar una fuente falta una de las dos escenas: se lee transparente y su `<tex>_valid` vale 0. El alfa llega ya multiplicado (*premultiplied*).
- No hay parámetros `switch`, porque OBS ya le da su atajo a cada transición, ni resolución de proceso; para aligerar, usa `scale` en los pases intermedios.
- El pack se compila al cargarse, así que el primer cambio de escena no se traba. El audio se funde de una escena a la otra.

### Recarga en caliente

Cada 0.75 s el filtro revisa la fecha y el tamaño de los archivos del pack activo. Si cambió algo, vuelve a leer el manifiesto y recompila. Cuando un shader no compila, el filtro deja pasar la imagen sin efecto y muestra el error en **Estado**, en las propiedades.

### Reglas de compatibilidad D3D11/OpenGL

OBS traduce los `.effect` a GLSL en Linux y macOS. Para que un mismo archivo funcione en todos lados:

- Usa casts con sintaxis de función (`float(i)`, `int(x)`); los casts estilo C no se traducen.
- Dentro de bucles, usa `tex.SampleLevel(sampler, uv, 0.0)` en lugar de `Sample`.
- Los bucles deben tener un límite constante; para un límite dinámico usa `if (i >= n) break;`.
- No nombres variables `sample`, `input`, `output`, `half`, `filter` ni `texture`.

---

## Notas de Tele de tubo

![Un perro gigante atacando la Ciudad de México, visto en cuatro presets: Trinitron 90s en 4:3, tele de los 60 en blanco y negro, Trinitron panorámica y fósforo ámbar](docs/crt-tube.jpg)

*Presets Trinitron 90s (4:3), Tele de los 60, Trinitron panorámica y Fósforo ámbar, dibujados con el plugin fuera de OBS. Imagen original generada con Gemini.*

- Ocho pases: **líneas** (un solo color por línea de barrido), **ancho de banda** (definición horizontal), **haz** (curva, líneas y barrido), **fósforo lento** a 1/2 de resolución, tres de **resplandor** a 1/4 y **tubo** (rejilla, hilos y vidrio).
- **Encendido y apagado:** con la casilla *Encendida* o su atajo (Ajustes → Atajos, en la fuente que tiene el filtro). Al apagar, la imagen se aplasta en una línea y luego en un punto, y el fósforo sigue mostrando la última imagen un par de segundos; el rojo se va primero, por eso termina verdosa. Al encender se abre desde una línea, oscura y algo grande, y se acomoda.
- **Rejilla de apertura:** franjas RGB verticales y continuas, como en las Trinitron. Su promedio es 1, así que no oscurecen la imagen. Se adaptan al tamaño de la fuente en la escena, sin manchas de color al achicarla.
- **Para transmitir**, usa tríos de 6 px o más (preset *Trinitron para transmitir*). Con x264 a 6 Mbps y 1080p, las franjas de 3 px conservaron el 20 % de su color y las de 6 px, el 92 %.
- **Movimiento:** grano por línea, temblor de líneas, barra de zumbido (los 60 Hz de la corriente contra los 59.94 del video, una vuelta cada 17 s) y un parpadeo de 3 % como máximo. En 0, la imagen queda quieta.
- **Presets:** cambian todos los controles menos *Fuera de la pantalla* y *Encendida*. Los de un solo color no usan rejilla, porque esos tubos no la tenían.
- **Costo:** 1.6 ms por cuadro a 1080p en una GTX 1650 Ti; apagada, 0.4 ms.

## Notas de Lluvia digital

![La lluvia en cuatro estilos: película 1999, película 2003, tres capas y una escena donde los caracteres pasan entre una columna y una persona](docs/digital-rain.jpg)

*Presets Película 1999, Película 2003, Tupida (tres capas) y Entre los objetos, dibujados con el plugin fuera de OBS sobre la escena de prueba del [Depth Contract](https://github.com/hjmeneses/schnusky-depth).*

- Trece pases: **lluvia** (los caracteres, sin color), **luz** a 1/2 de resolución, diez de **resplandor** (cinco desenfoques, cada uno del doble de ancho, de 1/2 a 1/16) y **composición** (colores, imagen y fondo).
- **Estilos de película:** siguen el análisis de [Rezmason/matrix](https://github.com/Rezmason/matrix). Tienen sus propios controles; los de *Estilo Libre* no los cambian.
- **Revela la imagen:** la fuente se ve a través de los caracteres. Con *Fondo transparente*, un texto queda hecho de lluvia.
- **Profundidad:** acepta el mapa del Depth Contract; [Schnusky Depth Engine](https://github.com/hjmeneses/schnusky-depth-engine) lo llena solo. *Oclusión* pasa la lluvia entre los objetos; *Por bandas* le da a cada distancia su propio tamaño y brillo. *Derrame* ajusta cuánta luz alcanza la orilla de lo que la tapa.
- **Costo:** por cuadro a 1080p en una GTX 1650 Ti, 1.1 ms en los estilos de película y 1.9 ms en el Libre con tres capas.
- **Créditos:** glifos de la película de Rezmason/matrix (MIT); katakana y números de Noto Sans JP (OFL). Los avisos están en `data/packs/digital-rain/CREDITS.txt`.

## Notas de Títulos voladores

![Cuatro momentos: la pausa de lectura con el contorno de luz, la estela hacia la cámara, la llegada de los créditos finales y un escudo de colores con su estela](docs/flying-titles.jpg)

*Pausa de lectura, salida de los créditos iniciales, llegada de los finales y escudo, dibujados con el plugin fuera de OBS.*

- **Dónde ponerlo:** en una escena que contenga tu texto (o un PNG con transparencia), no en el texto directo: así el efecto tiene todo el lienzo para la estela.
- **Reproducción:** en bucle; una vez, con la casilla *Disparar* o su atajo (Ajustes → Atajos, en la fuente que tiene el filtro); o a mano con *Progreso*. Cada cambio de la casilla empieza la secuencia desde el principio.
- **La estela** es la suma de muchas copias de la letra que convergen en un punto. Tres pases encadenados (6 × 5 × 5) equivalen a 150 copias; con *Calidad* alta son 288. Otros tres hacen el relleno, a media resolución.
- **Tipografía hueca:** para fuentes de contorno. La línea de la fuente es la luz, así que conserva sus esquinas y trazos dobles. Con ellas prueba una exposición de 3.
- **Escudo:** cada forma de color se extruye por separado y conserva su color. *Se ve a través de la estela* ajusta cuánto se distingue el dibujo.
- **Costo:** por cuadro a 1080p en una GTX 1650 Ti, unos 2.2 ms en la pausa de lectura, 2.6 ms con la estela y hasta 3.5 ms cuando llena la pantalla.

## Notas de Suelo mojado

![Cuatro presets: una calle de noche con charcos, la misma con gotas de lluvia, un espejo de agua y un texto anaranjado reflejado en el asfalto](docs/wet-floor.jpg)

*Presets Calle de noche, Lluvia y Espejo de agua, y un texto con transparencia, dibujados con el plugin fuera de OBS.*

- **Dónde ponerlo:** el piso ocupa la parte baja de la fuente. Un texto necesita ese espacio: pon el filtro en una escena que lo contenga, no en el texto directo. *Línea del suelo* va donde se apoya el texto o el sujeto.
- **Acomodo:** *Tapar lo de abajo* deja la imagen en su lugar; *Subir* y *Encoger* le hacen espacio al piso.
- **Piso:** *Asfalto*, *El de la imagen* (moja el suelo que ya sale en ella) o *Transparente*, que deja solo el reflejo para ponerlo sobre otra fuente.
- **Ocho pases:** **piso** (charcos, asfalto, ondas y gotas en perspectiva), **luz** a 1/2 de resolución, dos de **reflejo cercano** a 1/2, tres de **reflejo rugoso** a 1/4 y **composición**. El desenfoque crece con la distancia al muro y es mayor a lo largo que a lo ancho, como en el asfalto real.
- **Costo:** de 1.7 a 2 ms por cuadro a 1080p en una GTX 1650 Ti; el más caro es *Lluvia*.
- **Límite:** *El de la imagen* moja todo lo que está debajo de la línea, también a una persona parada ahí.

## Notas de Emblema giratorio

![Seis momentos: el murciélago sobre un atardecer, dos cuadros del giro, la escena nueva de una ciudad de noche, un escudo hexagonal y una estrella dorada](docs/spinning-emblem.jpg)

*La transición con el murciélago en cuatro momentos, con una imagen propia y con la estrella, dibujada con el plugin fuera de OBS.*

- **Duración:** prueba con 1500 ms. OBS la pide junto a la lista de transiciones.
- **Silueta:** crece hasta la mitad de la transición y vuelve a su tamaño, sin girar. Con *Imagen* usa tu PNG con transparencia y sus colores; *Ninguna* deja solo el giro.
- **Halo:** separa la silueta de una escena oscura. Con un color negro es una sombra.
- **Vueltas:** usa números enteros; con otros, la escena nueva termina inclinada y salta.
- **Desenfoque:** 512 copias por píxel en tres pases encadenados (8 × 8 × 8), sin grano. Se promedia en luz lineal, así que las luces dejan estelas brillantes.
- **Costo:** por cuadro a 1080p en una GTX 1650 Ti, de 0.5 a 1.8 ms; el máximo es en el instante en que se mezclan las dos escenas. Quieta no cuesta nada y a los 10 segundos suelta su memoria de video.

## Notas de Optical Bokeh

- Corre a media resolución en seis pases: **prefiltro** (lee la fuente a su tamaño original, reconstruye las altas luces en cada lectura y calcula el CoC), dos **reducciones** (1/4 y 1/8 de resolución), **bokeh** (gather con kernel de diafragma), **limpieza** (promedia el ruido del gather) y **composición** (mezcla según el CoC y regresa a sRGB).
- **Sin granulado:** cada píxel gira la espiral de muestras, y cuando la separación entre muestras es mayor que un píxel, el bokeh lee de una copia reducida. Así una luz más chica que esa separación aparece en todas las muestras y no solo en algunas. La limpieza promedia lo que queda, sin tocar las zonas enfocadas.
- **Altas luces:** el video SDR recorta en 1.0. *Ganancia* les devuelve energía; sin ella, los discos se ven grises en lugar de brillantes.
- **Enfoque:** sin máscara, el desenfoque es uniforme. Si eliges otra fuente como máscara (blanco = nítido), por ejemplo la salida de Background Removal, el sujeto queda enfocado. Con *Mapa de profundidad* puedes usar cualquier fuente en escala de grises. También acepta un archivo de mapa de profundidad de 16 bits empaquetado en rojo y verde (*Mapa de profundidad (Depth Contract)*, 1 = cerca), que tiene prioridad sobre la máscara.
- **Aperturas PNG:** imagen cuadrada, blanco = luz que pasa. Para generar más, usa `scripts/make_apertures.py`.
- **Costo:** el pase de bokeh hace `calidad` lecturas por píxel a media resolución, el triple si hay aberración cromática; la limpieza agrega 25 lecturas. Si tu GPU sufre, empieza con 64.

## Limitaciones conocidas

- Los packs trabajan en SDR/sRGB. En un lienzo HDR la imagen que reciben se convierte a SDR y pierde sus luces HDR; con una transición, solo mientras corre.
- La profundidad depende de la máscara, del mapa o del video con mapa que le des; el plugin no estima profundidad.
- Los pases están limitados a 32 por pack.

## Transparencia y uso de IA

Siguiendo las [directrices de recursos de OBS](https://obsproject.com/forum/resources/) y la [política de IA de OBS Studio](https://github.com/obsproject/obs-studio/blob/master/CONTRIBUTING.md#aimachine-learning-policy):

- **Asistencia de IA:** Este plugin se desarrolló con apoyo de asistentes de programación de IA para el motor de packs en C, los shaders de los packs, los scripts de simulación, el CI multiplataforma y la documentación, bajo dirección, revisión y pruebas del autor.
- **Verificación y pruebas:** Compilado en CI para Windows, macOS y Ubuntu, y probado en vivo en OBS Studio 33 en Windows (Optical Bokeh con apertura de hojas y PNG, Halación de película y Tele de tubo). Los paquetes de macOS y Linux salen del mismo código sin pruebas en hardware.

## Licencia

GPL-2.0-or-later, igual que libobs.

---

## English

A native OBS Studio plugin that runs multi-pass effects packaged as *packs*. A pack is a folder with a `pack.json` and its `.effect` files; the plugin builds the UI, chains the passes and **hot-reloads** when you save changes. Adding a new effect does not require recompiling.

It ships with seven packs, six for filters and one for scene transitions:

- **Schnusky Optical Bokeh**: a lens simulator with an N-blade aperture, blade curvature, Petzval-style swirl, cat's eye, anamorphic squeeze, catadioptric mirror, spherical aberration, onion rings, chromatic aberration and PNG apertures. It includes 8 presets.
- **CRT television**: an aperture-grille tube with a cylindrical screen, damper wires and scanlines that widen with brightness. It includes 7 presets: three Trinitrons, a studio monitor, a 60s TV set and green or amber phosphor. It turns on and off with a hotkey.
- **Digital rain**: falling columns of characters, in the style of the films (1999 and 2003) or a free one. It can also reveal the picture and, with a depth map, pass behind what is in front. It includes 6 presets.
- **Flying titles**: your text arrives from space and leaves a streak of light toward the camera, as in the credits of 70s superhero films. It does opening credits, closing credits and color emblems, and it can be triggered with a hotkey. It includes 6 presets.
- **Wet floor**: the picture is reflected on a wet floor in perspective, with sharp puddles, damp asphalt that stretches the lights, ripples and drops. The floor can be asphalt, the picture's own or transparent. It includes 7 presets.
- **Spinning emblem** (transition): the scene spins faster and faster, switches to the new one mid-spin and slows down while a silhouette comes toward the camera, as in 60s superhero TV. The silhouette is a bat, a star or your PNG. It includes 4 presets.
- **Film halation**: a short example pack, meant to be used as a template.

<img src="docs/obs-capture.png" alt="OBS capture: on the left, points of light turned into 9-blade bokeh discs; on the right, red halation around the lights and the text" width="900">

*Captured in OBS Studio 33: Optical Bokeh with default values (left) and Film halation (right). The preset image above comes from `scripts/simulate_bokeh.py`, a NumPy replica of the shaders, not from OBS.*

**Status:** version 0.6.1, built for OBS 33 and tested on Windows. The macOS and Ubuntu packages are built from the same code and untested on those platforms.

### Install

Download the package for your system from **Releases**, or from **Actions** (artifacts of each build).

| OS | Package | Where it goes |
|---|---|---|
| Windows | `schnusky-fx-<version>-windows-x64.zip` | Unzip into `C:\ProgramData\obs-studio\plugins\`. You should end up with `…\plugins\schnusky-fx\schnusky-fx.dll` next to `…\plugins\schnusky-fx\data\` |
| macOS | `.pkg` or universal `.tar.xz` | The `.pkg` installs itself |
| Ubuntu 26.04 | `.deb` or `.tar.xz` | `sudo apt install ./schnusky-fx-*.deb` |

On Windows, `C:\ProgramData\obs-studio\plugins` usually does not need administrator rights.

Then, in OBS:

- **Effects:** **Filters → + → Schnusky FX** on any source.
- **Transitions:** **Scene Transitions → + → Schnusky FX**, with any duration you like. It also works to show or hide a source (right-click it → *Show Transition*). The preview in its properties plays in a loop, so you see every setting as you move it.

#### User packs

Copy your pack folders here (the filter shows the exact path):

- Windows: `%APPDATA%\obs-studio\plugin_config\schnusky-fx\packs\`
- macOS: `~/Library/Application Support/obs-studio/plugin_config/schnusky-fx/packs/`
- Linux: `~/.config/obs-studio/plugin_config/schnusky-fx/packs/`

Then press **Reload packs**. A user pack with the same `id` as a bundled one replaces it.

#### Processing resolution

With a very large source, for example a 6K image scaled down in the scene, the effect works at the source's full size and can drop the frame rate of all of OBS. **Processing resolution** (Original, 2160p, 1440p, 1080p or 720p) caps the short side the passes work at. The source is halved step by step, averaging, and the result is stretched back to its size. In a test with a 6K image and Optical Bokeh, OBS went from 18 fps with skipped frames to a steady 30 fps at 1080p.

#### Video with its depth next to it

*Since version 0.6.0.* The bokeh and the digital rain can use the depth of a **video** without computing anything live: the map is inside the same file, next to the picture, so they never drift apart.

1. Prepare the video with [`depth_video.py`](https://github.com/hjmeneses/schnusky-depth/blob/main/tools/depth_video.py), from Schnusky Depth. It computes the map once and writes a video twice as wide: the picture on the left and the map in gray on the right (white = near).
2. Add it to OBS as a media source and give it the Schnusky FX filter.
3. Set **Depth in the video** to **To the right of the picture**. The source goes back to its normal width and the effect gets the map. A map below the picture works too.
4. Tune the effect: in the bokeh, *Focus distance*; in the rain, *Rain of the film styles* or the front and back layers.

The setting belongs to the engine, not the pack: any pack with the `depth_map` parameter gets the map unchanged. On a GTX 1650 Ti, the double-width 1080p video costs 1.1 ms more per frame than a normal one in 8 bits, and 3.5 ms more in 10 bits. If you turn the filter off, OBS shows both halves.

### Build (CI)

The project is based on [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate). GitHub Actions builds the binaries, so you do not need a toolchain on your machine.

| Event | Result |
|---|---|
| Push to `main` | Format check and packaged build for Windows x64, universal macOS and Ubuntu 26.04. The packages are kept as run artifacts. |
| Pull request | Unpackaged build, to check that it compiles. |
| Tag `X.Y.Z` (or `X.Y.Z-beta1`, `-rc1`) | `Release` build and a **published release** with the packages, the change list and checksums attached. |
| Actions → *Dispatch* → `build` | Manual build. |

To publish a version, bump the number in `buildspec.json` (`"version"`) and tag it:

```bash
git tag 0.1.0 && git push origin 0.1.0
```

The build uses *warnings as errors*. Before pushing, format with **clang-format 19** (`build-aux/run-clang-format`) and **gersemi** (`build-aux/run-gersemi`), or the *Check Formatting* job fails.

#### Local build (optional)

```bash
# Ubuntu (apt install libobs-dev cmake ninja-build build-essential)
cmake --preset ubuntu-x86_64 -DBUILD_PACK_LINT=ON
cmake --build --preset ubuntu-x86_64

# Windows (Visual Studio 2022): downloads the OBS dependencies by itself
cmake --preset windows-x64
cmake --build --preset windows-x64 --config RelWithDebInfo
```

`-DBUILD_PACK_LINT=ON` builds `fx-pack-lint`, which validates a pack without opening OBS:

```bash
./build_x86_64/fx-pack-lint data/packs/optical-bokeh
```

### Pack format

```
my-effect/
├── pack.json
├── pass1.effect
├── pass2.effect
└── textures/…        (optional)
```

#### `pack.json`

```jsonc
{
  "id": "my-effect",                       // unique; used in the settings keys
  "name": { "es-MX": "Mi efecto", "en-US": "My effect" },  // or a plain string
  "version": "1.0.0",
  "author": "Me",
  "description": "…",

  "params": [
    { "id": "radius", "type": "float", "min": 0, "max": 10, "step": 0.1, "default": 2,
      "label": "Radius", "group": "Shape", "tooltip": "…", "suffix": " px" }
  ],

  "passes": [
    { "effect": "pass1.effect", "output": "blur", "scale": 0.5, "format": "rgba16f",
      "inputs": { "image": "source" } },
    { "effect": "pass2.effect", "inputs": { "image": "source", "blur": "blur" } }
  ],

  "presets": [
    { "name": "Soft", "values": { "radius": 1.5 } }
  ]
}
```

**Parameter types** (the `id` is the name of the `uniform` in the `.effect`):

| type | UI in OBS | uniform |
|---|---|---|
| `float` | slider | `float` |
| `int` | integer slider | `float` or `int` (the engine detects which) |
| `bool` | checkbox | `float` (0/1) or `bool` |
| `switch` | checkbox with a hotkey; only the first one in a pack gets the hotkey | `float` (0/1), plus `<id>_time` and `<id>_before` |
| `list` | combo; `options: [{label, value}]` | `float` or `int` |
| `color` | picker with alpha; `"#RRGGBB"` or `"#AARRGGBB"` | `float4` or `float3` |
| `source` | list of OBS sources and scenes | `texture2d` |
| `image` | file picker; the path may be relative to the pack | `texture2d` |

Any text (`name`, `label`, `group`, `tooltip`, `description`, `options[].label`, `presets[].name`) accepts a string or an object per language. If OBS's language is missing, the engine uses the same language from another region, then `en-US`, and finally the first one it finds.

A `switch` also takes `hotkey` (the hotkey's text) and `settle`: how many seconds after being switched off the engine stops drawing every pass but the last. The hotkey is listed under the source that has the filter, and its state is saved with the scene collection.

**Passes:**

- Each pass draws to a texture named by `output`. The **last** pass draws straight to the filter's output, so its `output` and `scale` are ignored.
- `inputs` binds each `uniform texture2d` to `"source"` (the unprocessed source, at processing resolution), `"source_full"` (the source at its original size, to read it with a footprint of your own) or to the `output` of an earlier pass. If you leave it out, `image` gets the previous pass. OBS allows 8 textures per pass, counting any source and image parameters it reads.
- `"prev:<output>"` in `inputs` gives what that pass drew in the previous frame, even for the same pass or a later one (the last pass cannot be read). Use it for trails and persistence. It does not exist on the first frame, nor when coming back after 10 seconds without being drawn, because the engine frees its memory: check `<tex>_valid`.
- `scale`: from 0.05 to 4, relative to the source size.
- `format`: `rgba16f` (the default, allows values above 1), `rgba32f`, `rgba8` or `r16f`.
- `technique`: `Draw` by default.

#### Transition packs

A pack is a `"filter"` (the default) or a `"transition"`, set with `"type"`. Each one shows up only in its own list: filters under *Filters*, transitions under *Scene Transitions*.

With `"type": "transition"`, passes read `"source_a"` (the outgoing scene) and `"source_b"` (the incoming one) instead of `"source"`. If the first pass declares no `inputs`, it gets both under those names. This whole pack fades from one scene to the other:

```jsonc
// pack.json
{ "id": "my-fade", "type": "transition", "name": "My fade",
  "passes": [ { "effect": "fade.effect" } ] }
```

```hlsl
// in fade.effect
uniform texture2d source_a;
uniform texture2d source_b;
uniform float transition_time;
// …
return lerp(source_a.Sample(s, uv), source_b.Sample(s, uv), transition_time);
```

- At `transition_time` 0 draw exactly scene A and at 1 scene B, or there will be a visible jump at the start and the end.
- `elapsed_time` starts at 0 with every transition, and `"prev:<output>"` keeps nothing from the previous one.
- When showing or hiding a source, one of the two scenes is missing: it reads as transparent and its `<tex>_valid` is 0. Alpha comes premultiplied.
- There are no `switch` parameters, since OBS already gives each transition its hotkey, and no processing resolution; to make it lighter, use `scale` in the intermediate passes.
- The pack is compiled when it loads, so the first scene change does not stutter. Audio crossfades from one scene to the other.

#### Automatic uniforms

The engine fills these uniforms if the `.effect` declares them:

| uniform | value |
|---|---|
| `uv_size`, `uv_pixel_interval` | size of the current pass and its inverse |
| `source_size` | size of the original source |
| `elapsed_time` | seconds since the filter was created |
| `frame_time` | seconds since the previous frame |
| `transition_time` | in a transition, the progress from 0 to 1 |
| `<switch>_time`, `<switch>_before` | seconds since the switch changed, and how long the previous state lasted |
| `<tex>_texel`, `<tex>_size` | for each bound texture (inputs and `source`/`image` parameters) |
| `<tex>_valid` | `1.0` if the optional texture exists and `0.0` if not |

#### Hot reload

Every 0.75 s the filter checks the date and size of the active pack's files. If anything changed, it rereads the manifest and recompiles. When a shader fails to compile, the filter passes the image through unchanged and shows the error under **Status** in the properties.

#### D3D11/OpenGL compatibility rules

OBS translates `.effect` files to GLSL on Linux and macOS. For one file to work everywhere:

- Use function-style casts (`float(i)`, `int(x)`); C-style casts are not translated.
- Inside loops, use `tex.SampleLevel(sampler, uv, 0.0)` instead of `Sample`.
- Loops need a constant bound; for a dynamic bound use `if (i >= n) break;`.
- Do not name variables `sample`, `input`, `output`, `half`, `filter` or `texture`.

### CRT television notes

<img src="docs/crt-tube.jpg" alt="A giant dog attacking Mexico City, seen through four presets: 90s Trinitron in 4:3, black-and-white 60s TV set, widescreen Trinitron and amber phosphor" width="900">

*Presets 90s Trinitron (4:3), 60s TV set, Widescreen Trinitron and Amber phosphor, rendered with the plugin outside OBS. Original image generated with Gemini.*

- Eight passes: **lines** (a single color per scanline), **bandwidth** (horizontal detail), **beam** (curve, scanlines and sweep), **slow phosphor** at 1/2 resolution, three **glow** passes at 1/4 and **tube** (grille, wires and glass).
- **Power on and off:** with the *Powered on* checkbox or its hotkey (Settings → Hotkeys, under the source that has the filter). When it turns off, the picture collapses into a line and then a dot, and the phosphor keeps showing the last picture for a couple of seconds; red goes first, so it ends up greenish. When it turns on, it opens from a line, dark and slightly oversized, and settles.
- **Aperture grille:** continuous vertical RGB stripes, as in Trinitron sets. They average to 1, so they do not darken the picture. They adapt to the source's size in the scene, with no color blotches when it is scaled down.
- **When streaming**, use triads of 6 px or more (*Trinitron for streaming* preset). With x264 at 6 Mbps and 1080p, 3 px stripes kept 20% of their color and 6 px stripes kept 92%.
- **Motion:** per-line grain, line jitter, a hum bar (60 Hz mains against 59.94 Hz video, one round every 17 s) and a flicker of 3% at most. At 0 the picture stays still.
- **Presets** change every control except *Outside the screen* and *Powered on*. The single-color ones use no grille, because those tubes had none.
- **Cost:** 1.6 ms per frame at 1080p on a GTX 1650 Ti; 0.4 ms when off.

### Digital rain notes

<img src="docs/digital-rain.jpg" alt="The rain in four styles: 1999 film, 2003 films, three layers, and a scene where the characters pass between a column and a person" width="900">

*Presets 1999 film, 2003 films, Dense (three layers) and Between the objects, rendered with the plugin outside OBS over the [Depth Contract](https://github.com/hjmeneses/schnusky-depth) test scene.*

- Thirteen passes: **rain** (the characters, without color), **light** at 1/2 resolution, ten **glow** passes (five blurs, each twice as wide, from 1/2 to 1/16) and **composite** (colors, picture and background).
- **Film styles** follow the analysis in [Rezmason/matrix](https://github.com/Rezmason/matrix). They have their own controls; the *Free style* ones do not change them.
- **Reveals the picture:** the source shows through the characters. With *Transparent background*, a text ends up made of rain.
- **Depth:** it takes the Depth Contract map; [Schnusky Depth Engine](https://github.com/hjmeneses/schnusky-depth-engine) fills it in by itself. *Occlusion* passes the rain between the objects; *Bands* gives each distance its own size and brightness. *Spill* sets how much light reaches the edge of what covers it.
- **Cost:** per frame at 1080p on a GTX 1650 Ti, 1.1 ms in the film styles and 1.9 ms in the Free style with three layers.
- **Credits:** film glyphs from Rezmason/matrix (MIT); katakana and digits from Noto Sans JP (OFL). The notices are in `data/packs/digital-rain/CREDITS.txt`.

### Flying titles notes

<img src="docs/flying-titles.jpg" alt="Four moments: the reading pause with the outline of light, the streak toward the camera, the arrival of the closing credits and a color emblem with its streak" width="900">

*Reading pause, exit of the opening credits, arrival of the closing credits and emblem, rendered with the plugin outside OBS.*

- **Where to put it:** on a scene that holds your text (or a PNG with transparency), not on the text itself: that gives the effect the whole canvas for the streak.
- **Playback:** in a loop; once, with the *Trigger* checkbox or its hotkey (Settings → Hotkeys, under the source that has the filter); or by hand with *Progress*. Every change of the checkbox starts the sequence from the beginning.
- **The streak** is the sum of many copies of the letter converging on a point. Three chained passes (6 × 5 × 5) are worth 150 copies; with high *Quality* it is 288. Another three make the fill, at half resolution.
- **Hollow typeface:** for outline fonts. The font's line is the light, so it keeps its corners and double strokes. Try an exposure of 3 with them.
- **Emblem:** each color shape is extruded separately and keeps its color. *Shows through the streak* sets how clearly the drawing is seen.
- **Cost:** per frame at 1080p on a GTX 1650 Ti, about 2.2 ms in the reading pause, 2.6 ms with the streak and up to 3.5 ms when it fills the screen.

### Wet floor notes

<img src="docs/wet-floor.jpg" alt="Four presets: a street at night with puddles, the same one with raindrops, a water mirror and orange text reflected on the asphalt" width="900">

*Street at night, Rain and Water mirror presets, and text with transparency, rendered with the plugin outside OBS.*

- **Where to put it:** the floor takes the lower part of the source. Text needs that room: put the filter on a scene that contains it, not on the text itself. *Floor line* goes where the text or subject stands.
- **Placement:** *Cover what is below* leaves the picture where it is; *Move up* and *Shrink* make room for the floor.
- **Floor:** *Asphalt*, *The picture's own* (wets the ground already in it) or *Transparent*, which leaves only the reflection to lay over another source.
- **Eight passes:** **ground** (puddles, asphalt, ripples and drops in perspective), **light** at 1/2 resolution, two of **near reflection** at 1/2, three of **rough reflection** at 1/4 and **composite**. The blur grows with the distance to the wall and is longer than it is wide, as on real asphalt.
- **Cost:** 1.7 to 2 ms per frame at 1080p on a GTX 1650 Ti; *Rain* is the most expensive.
- **Limit:** *The picture's own* wets everything below the line, including a person standing there.

### Spinning emblem notes

<img src="docs/spinning-emblem.jpg" alt="Six moments: the bat over a sunset, two frames of the spin, the new scene of a city at night, a hexagonal badge and a golden star" width="900">

*The transition with the bat at four moments, with a custom image and with the star, rendered with the plugin outside OBS.*

- **Duration:** try 1500 ms. OBS asks for it next to the transition list.
- **Silhouette:** it grows until the middle of the transition and goes back to its size, without spinning. *Image* uses your PNG with transparency and its colors; *None* leaves only the spin.
- **Halo:** separates the silhouette from a dark scene. With a black color it becomes a shadow.
- **Turns:** use whole numbers; with others, the new scene ends tilted and jumps.
- **Blur:** 512 copies per pixel in three chained passes (8 × 8 × 8), with no grain. It averages in linear light, so lights leave bright streaks.
- **Cost:** per frame at 1080p on a GTX 1650 Ti, 0.5 to 1.8 ms; the peak is the moment both scenes are blended. Idle it costs nothing, and after 10 seconds it releases its video memory.

### Optical Bokeh notes

- It runs at half resolution in six passes: **prefilter** (reads the source at its original size, rebuilds highlights on each read and computes the CoC), two **downsamples** (1/4 and 1/8 resolution), **bokeh** (gather with an aperture kernel), **cleanup** (averages the gather noise) and **composite** (blends by CoC and goes back to sRGB).
- **No grain:** each pixel rotates the sample spiral, and when the spacing between samples is larger than a pixel, the bokeh reads from a downsampled copy. That way a light smaller than that spacing lands in every sample instead of only some. The cleanup pass averages what is left, without touching in-focus areas.
- **Highlights:** SDR video clips at 1.0. *Gain* gives them energy back; without it the discs look gray instead of bright.
- **Focus:** without a mask, the blur is uniform. If you pick another source as the mask (white = sharp), for example the output of Background Removal, the subject stays in focus. With *Depth map* you can use any grayscale source. It also takes a 16-bit depth map file packed into red and green (*Depth map (Depth Contract)*, 1 = near), which takes priority over the mask.
- **PNG apertures:** a square image, white = light passes. To make more, use `scripts/make_apertures.py`.
- **Cost:** the bokeh pass reads `quality` samples per pixel at half resolution, three times that with chromatic aberration; the cleanup adds 25 reads. If your GPU struggles, start at 64.

### Known limitations

- Packs work in SDR/sRGB. On an HDR canvas the image they receive is converted to SDR and loses its HDR highlights; with a transition, only while it runs.
- Depth depends on the mask, the map or the video with a map you give it; the plugin does not estimate depth.
- Passes are limited to 32 per pack.

### Development Transparency & AI Disclosure

In compliance with the [OBS Project Resource Guidelines](https://obsproject.com/forum/resources/) and the [OBS AI/Machine Learning Policy](https://github.com/obsproject/obs-studio/blob/master/CONTRIBUTING.md#aimachine-learning-policy):

- **AI Assistance:** This plugin was developed with the assistance of AI coding tools for the C pack engine, the pack shaders, the simulation scripts, cross-platform CI, and documentation, under the author's direction, review, and testing.
- **Verification & Testing:** Built in CI for Windows, macOS, and Ubuntu, and tested live in OBS Studio 33 on Windows (Optical Bokeh with blade and PNG apertures, Film halation and CRT television). The macOS and Linux packages are built from the same code and untested on hardware.

## License

GPL-2.0-or-later, like libobs.
