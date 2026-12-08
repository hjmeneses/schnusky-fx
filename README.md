# Schnusky FX Engine

**SchnuskySoft — Independent Software Lab**

Plugin nativo para OBS Studio que ejecuta efectos multipase empaquetados como *packs*. Un pack es una carpeta con un `pack.json` y sus `.effect`; el plugin genera la interfaz, encadena los pases y **recarga en caliente** al guardar cambios. Agregar un efecto nuevo no requiere recompilar.

Incluye dos packs:

- **Schnusky Optical Bokeh**: simulador de lente con diafragma de N hojas, curvatura, swirl tipo Petzval, cat's eye, anamórfico, espejo catadióptrico, aberración esférica, anillos de cebolla, aberración cromática y aperturas PNG. Trae 8 presets.
- **Halación de película**: pack de ejemplo corto, para usarlo como plantilla.

![Presets de Optical Bokeh](docs/preview.png)

*La vista previa sale de `scripts/simulate_bokeh.py`, una réplica en NumPy de los shaders. No es una captura de OBS.*

---

## Instalación

Descarga el paquete de tu sistema desde **Actions** (artefactos de cada build) o desde **Releases**.

| SO | Paquete | Dónde va |
|---|---|---|
| Windows | `schnusky-fx-<versión>-windows-x64.zip` | Descomprime en `C:\ProgramData\obs-studio\plugins\`. Debe quedar `…\plugins\schnusky-fx\bin\64bit\schnusky-fx.dll` junto a `…\plugins\schnusky-fx\data\` |
| macOS | `.pkg` o `.tar.xz` universal | El `.pkg` lo instala solo |
| Ubuntu 24.04 | `.deb` o `.tar.xz` | `sudo apt install ./schnusky-fx-*.deb` |

En Windows, `C:\ProgramData\obs-studio\plugins` normalmente no requiere permisos de administrador.

Después, en OBS: **Filtros → + → Schnusky FX** en cualquier fuente.

### Packs del usuario

Copia las carpetas de tus packs aquí (el filtro muestra la ruta exacta):

- Windows: `%APPDATA%\obs-studio\plugin_config\schnusky-fx\packs\`
- macOS: `~/Library/Application Support/obs-studio/plugin_config/schnusky-fx/packs/`
- Linux: `~/.config/obs-studio/plugin_config/schnusky-fx/packs/`

Luego pulsa **Recargar packs**. Si un pack del usuario tiene el mismo `id` que uno incluido, lo reemplaza.

---

## Compilación (CI)

El proyecto está basado en [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate). GitHub Actions compila los binarios, así que no necesitas un toolchain en tu máquina.

| Evento | Resultado |
|---|---|
| Push a `main` | Revisión de formato y build empaquetado para Windows x64, macOS universal y Ubuntu 24.04. Los paquetes quedan como artefactos del run. |
| Pull request | Build sin empaquetar, para comprobar que compila. |
| Tag `X.Y.Z` (o `X.Y.Z-beta1`, `-rc1`) | Build `Release` y un **release en borrador** con los paquetes adjuntos. |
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

**Tipos de parámetro** (el `id` es el nombre del `uniform` en el `.effect`):

| type | UI en OBS | uniform |
|---|---|---|
| `float` | slider | `float` |
| `int` | slider entero | `float` o `int` (el motor detecta cuál) |
| `bool` | checkbox | `float` (0/1) o `bool` |
| `list` | combo; `options: [{label, value}]` | `float` o `int` |
| `color` | selector con alfa; `"#RRGGBB"` o `"#AARRGGBB"` | `float4` o `float3` |
| `source` | lista de fuentes y escenas de OBS | `texture2d` |
| `image` | selector de archivo; la ruta puede ser relativa al pack | `texture2d` |

Cualquier texto (`name`, `label`, `group`, `tooltip`, `description`, `options[].label`, `presets[].name`) acepta un string o un objeto por idioma. Si falta el idioma de OBS, el motor usa el mismo idioma de otra región, luego `en-US` y al final el primero que encuentre.

**Pases:**

- Cada pase dibuja a una textura llamada `output`. El **último** pase dibuja directamente en la salida del filtro, así que su `output` y `scale` se ignoran.
- `inputs` asocia cada `uniform texture2d` con `"source"` (la fuente sin procesar) o con el `output` de un pase anterior. Si lo omites, `image` recibe el pase anterior.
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
| `<tex>_texel`, `<tex>_size` | para cada textura enlazada (entradas y parámetros `source`/`image`) |
| `<tex>_valid` | `1.0` si la textura opcional existe y `0.0` si no |

### Recarga en caliente

Cada 0.75 s el filtro revisa la fecha y el tamaño de los archivos del pack activo. Si cambió algo, vuelve a leer el manifiesto y recompila. Cuando un shader no compila, el filtro deja pasar la imagen sin efecto y muestra el error en **Estado**, en las propiedades.

### Reglas de compatibilidad D3D11/OpenGL

OBS traduce los `.effect` a GLSL en Linux y macOS. Para que un mismo archivo funcione en todos lados:

- Usa casts con sintaxis de función (`float(i)`, `int(x)`); los casts estilo C no se traducen.
- Dentro de bucles, usa `tex.SampleLevel(sampler, uv, 0.0)` en lugar de `Sample`.
- Los bucles deben tener un límite constante; para un límite dinámico usa `if (i >= n) break;`.
- No nombres variables `sample`, `input`, `output`, `half`, `filter` ni `texture`.

---

## Notas de Optical Bokeh

- Corre a media resolución en tres pases: **prefiltro** (linealiza, reconstruye altas luces y calcula el CoC), **bokeh** (gather con kernel de diafragma) y **composición** (mezcla según el CoC y regresa a sRGB).
- **Altas luces:** el video SDR recorta en 1.0. *Ganancia* les devuelve energía; sin ella, los discos se ven grises en lugar de brillantes.
- **Enfoque:** sin máscara, el desenfoque es uniforme. Si eliges otra fuente como máscara (blanco = nítido), por ejemplo la salida de Background Removal, el sujeto queda enfocado. Con *Mapa de profundidad* puedes usar cualquier fuente en escala de grises.
- **Aperturas PNG:** imagen cuadrada, blanco = luz que pasa. Para generar más, usa `scripts/make_apertures.py`.
- **Costo:** el pase de bokeh hace `calidad` lecturas por píxel a media resolución, el triple si hay aberración cromática. Si tu GPU sufre, empieza con 64.

## Limitaciones conocidas

- Se trabaja en SDR/sRGB; todavía no hay manejo específico de HDR.
- La profundidad depende de la máscara que le des; el plugin no estima profundidad.
- Los pases están limitados a 32 por pack.

## Licencia

GPL-2.0-or-later, igual que libobs.
