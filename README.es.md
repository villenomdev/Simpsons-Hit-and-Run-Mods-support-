[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Soporte de mods en Android 🍩

Un port para Android de *The Simpsons: Hit & Run* con soporte nativo para mods de PC.

Springfield está abierto al público: instala el APK universal, trae tu propia copia del juego de PC, deja un mod en la carpeta `mods` y selecciónalo dentro del juego. No hace falta un lanzador de escritorio, una DLL inyectada ni excavar en `Android/data`.

Solo se publica el **APK universal**. Contiene bibliotecas tanto `arm64-v8a` como `armeabi-v7a`, así que la misma descarga funciona en teléfonos modernos de 64 bits y en dispositivos antiguos de 32 bits.

## Qué hace este port

Los mods de PC se crearon para Windows y, en muchos casos, para funciones proporcionadas por Lucas' Mod Launcher. Este proyecto implementa las partes importantes de ese entorno directamente en el motor de Android, en lugar de intentar ejecutar código de Windows en un teléfono.

Entre las funciones destacadas se incluyen:

- **Carpetas de mods y archivos `.lmlm`** — coloca cualquiera de los dos en la carpeta `mods`.
- **Soporte de CustomFiles** — sustituciones de archivos sueltos, redirecciones de rutas, `AdditionalFiles` y búsqueda de archivos sin distinguir mayúsculas y minúsculas sobre los archivos `.rcf` originales.
- **Soporte de Lua** — `CustomFiles.lua`, ajustes de mods, PathHandlers, archivos generados y los scripts utilizados por los mods compatibles.
- **CustomText** — los títulos de las misiones, las instrucciones, los objetivos, los mensajes emergentes y los mensajes de fracaso proceden del mod, en lugar de filtrar texto del juego original en Springfield.
- **Audio y diálogos personalizados** — las voces, los sonidos de los coches, la música y los archivos Ogg Vorbis del mod se cargan desde el mod.
- **Tiendas e interiores personalizados** — vendedores del mod, conversaciones en tiendas, centros de interiores, mensajes para salir y restauración del control del jugador tras entrar en un interior.
- **Vistas previas en 3D en las cabinas telefónicas** — los coches del mod aparecen como perfiles laterales en 3D adecuados sobre el pedestal, en lugar de carcasas negras vacías.
- **Límites personalizados** — el mod puede aumentar límites compatibles como el grupo de vehículos; las misiones largas ya no están restringidas al antiguo límite de 25 etapas.
- **Scripts de misiones** — objetivos, condiciones, puntos de control, activadores y otros comandos adicionales utilizados por los mods de PC.
- **Soporte de menús** — el motor se encarga de las interfaces de los mods, los fondos estáticos de la cámara del menú y `NoMainMenuCameraAnimations`.
- **Correcciones de renderizado** — reflejos del entorno en la pintura de los coches y colores de materiales que se mantienen correctos en escenas oscuras. El alcalde Quimby vuelve a ser amarillo, como la naturaleza pretendía.
- **Safe Frontend** — si el menú de un mod se comporta mal, el juego puede usar el menú original completo manteniendo activo el resto del mod.
- **Gamelog de diagnóstico** — registros detallados para localizar archivos ausentes, comandos de script desconocidos, etapas de misiones, cierres inesperados y otros problemas de los mods.

Este sigue siendo un port experimental. Se prueba con mods reales en hardware real, pero cada mod es su propio pequeño accidente de tráfico a punto de ocurrir.

## Antes de empezar

Necesitas:

1. El APK universal de la versión más reciente.
2. Tu propia copia de la versión para PC de *The Simpsons: Hit & Run*.
3. Una carpeta de mod o un archivo `.lmlm`, si quieres jugar con mods.

No se incluyen recursos del juego en este repositorio ni en el APK. Debes proporcionar los archivos de tu propia copia del juego.

## Instalación

### 1. Instala el APK

Descarga el APK universal desde **Releases** e instálalo en tu dispositivo Android.

### 2. Inicia el juego una vez

Abre el juego y concede el permiso de almacenamiento que solicite.

### Por qué no necesitas tocar `Android/data`

En las versiones más recientes de Android, la carpeta privada de cada aplicación dentro de `Android/data/` está bloqueada: los administradores de archivos no pueden explorar libremente ni copiar archivos en la carpeta de otra aplicación allí, lo que hace que instalar archivos del juego y mods sea doloroso. Este port evita esa carpeta por completo.

En su lugar, solicita el permiso de **Acceso a todos los archivos** (`MANAGE_EXTERNAL_STORAGE`). Con ese permiso concedido, el juego lee y escribe en una carpeta normal y visible del almacenamiento interno compartido, `Internal storage/Simpsons Hit and Run/`, que cualquier administrador de archivos puede abrir. Los archivos del juego, los mods, la configuración, las partidas guardadas y `gamelog.txt` viven allí, así que puedes copiarlos, reemplazarlos y hacer copias de seguridad como con cualquier otra carpeta del teléfono. No hace falta root, ni un ordenador, ni excavar en carpetas restringidas de `Android/data`.

Si deniegas el permiso, el juego no podrá acceder a esa carpeta, así que concédelo antes de copiar los archivos del juego.

El juego crea esta estructura:

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

En la mayoría de los administradores de archivos, `/storage/emulated/0/` se muestra simplemente como **Almacenamiento interno**, así que busca:

```text
Internal storage/Simpsons Hit and Run/
```

### 3. Copia los archivos originales del juego

Copia los recursos de tu copia para PC en:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Esto incluye los archivos `.rcf` y carpetas como `movies/`, por ejemplo:

```text
files/
├── art.rcf
├── dialog.rcf
├── missions.rcf
├── music.rcf
├── scripts.rcf
├── sound.rcf
└── movies/
```

El conjunto exacto de archivos puede variar según la edición y el idioma. Copia los datos del juego tal como vinieron de tu instalación para PC.

### 4. Añade un mod

Coloca una carpeta de mod o un archivo `.lmlm` en:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Ejemplos:

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

No entierres el mod dentro de carpetas adicionales. En el caso de un mod extraído, su `Meta.ini` y `CustomFiles` deben estar directamente dentro de la propia carpeta del mod.

### 5. Selecciona el mod dentro del juego

1. Inicia el juego.
2. Abre **Options → Mods**.
3. Selecciona el mod con el que quieres jugar.
4. Cierra y vuelve a abrir el juego.

El reinicio es importante. Los mods reemplazan menús, scripts, misiones, sonidos y otros datos mientras el juego se está cargando, así que el mod seleccionado necesita un inicio nuevo para cargarse por completo.

Poner un mod en la carpeta `mods` no lo activa por sí solo. Selecciona **None / Vanilla** en **Options → Mods** y reinicia cuando quieras volver al juego original. Vanilla significa realmente vanilla: no se toma ningún archivo de las carpetas de mods.

## Safe Frontend

Algunos mods reemplazan todo el menú principal. Si el menú de un mod está roto, aparece en blanco o se cierra antes de que puedas llegar a las opciones, activa Safe Frontend.

Abre:

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

Establece:

```ini
safe_frontend=true
```

Después reinicia el juego.

Con Safe Frontend activado, el menú original se utiliza como un todo coherente mientras la jugabilidad del mod seleccionado permanece activa. Como se omite todo el árbol de recursos del menú, también se omiten los ajustes del menú y del HUD proporcionados a través de esos recursos.

Vuelve a ponerlo en `false` y reinicia para usar de nuevo el menú propio del mod.

## Solución de problemas

### El juego no encuentra los archivos originales

Comprueba que los archivos `.rcf` estén directamente dentro de:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

No deben estar dentro de otra carpeta `files` anidada.

### El mod no aparece en Options → Mods

Comprueba que la carpeta del mod o el archivo `.lmlm` esté directamente dentro de:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

En el caso de un mod extraído, abre su carpeta y confirma que `Meta.ini` esté allí. Si ves otra carpeta con el mismo nombre del mod dentro de ella, probablemente el mod se extrajo un nivel demasiado profundo.

### El mod estaba seleccionado, pero nada cambió

Cierra el juego por completo y vuelve a abrirlo. Seleccionar un mod no recarga los menús, los scripts y las misiones que ya están en memoria.

### El menú está roto o el juego se cierra inmediatamente

Activa `safe_frontend=true` como se describe arriba y reinicia. Si entonces el juego llega al menú original, el problema está en los recursos de la interfaz del mod o en un soporte de interfaz que aún no se ha implementado.

### Una misión se comporta de forma extraña o el juego se cierra

Activa el gamelog, reproduce el problema e inspecciona:

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

El gamelog puede activarse desde las opciones dentro del juego o estableciendo esto en `Simpsons_configuration.txt`:

```ini
enable_gamelog=true
```

Registra la configuración activa, las etapas de las misiones, los archivos ausentes, los comandos de script desconocidos, los errores de Lua y la información sobre cierres inesperados. Al informar de un problema, incluye el gamelog de la misma sesión, el nombre y la versión del mod, y una breve descripción de exactamente dónde ocurrió. Una captura de pantalla o un vídeo del momento ayuda más que un relato dramático del parte policial de Springfield.

## Limitaciones

Aún no están implementadas todas las funciones de Lucas' Mod Launcher.

En particular:

- Las DLL de Windows y los ganchos de memoria x86 no pueden ejecutarse en Android. Su comportamiento debe reimplementarse en el motor.
- Algunos trucos relacionados con personajes personalizados, tráfico, acciones de activadores, animaciones, misiones extra, comportamiento de las carreteras, estadísticas y límites internos adicionales están incompletos o no están implementados.
- Un mod puede cargarse y aun así fallar más tarde cuando una misión utiliza una función que el port aún no admite.
- No se garantiza que los mods funcionen solo porque funcionen en PC. La compatibilidad mejora a medida que se prueban más mods reales y las funciones ausentes del motor se implementan de forma general, en lugar de parchearse mod por mod.

Si un mod falla, el gamelog es el mejor lugar para empezar. Normalmente muestra si el problema es un archivo ausente, un comando desconocido, un objetivo o una condición no admitidos, o un cierre inesperado en el motor.

## Mods probados con éxito

La versión actual se probó en un dispositivo con:

- **Cops in Springfield** — misiones, texto y voces personalizados, tiendas, vistas previas en cabinas telefónicas, interiores, rutas de reintento y jugabilidad.
- **Some Law Enforcement** — menú personalizado, carga de Nueva partida, misiones, diálogos y jugabilidad.
- **Hell Inspector's Mod of Stupidity** — un mod de misiones completo, jugado en el dispositivo hasta su misión final, con pasajeros, zonas personalizadas y rutas de reintento. También puede funcionar junto con su mod de banda sonora como segundo mod activo.
- **Mods de skins en general** — los mods de skins de personajes cargan y aparecen en el juego como se espera.

Otros mods pueden funcionar, especialmente si utilizan las mismas funciones estándar, pero no todos se han probado.

## Mods cifrados: por qué este port no puede ejecutarlos

Algunos mods de PC se distribuyen **cifrados**. Sus autores usan la protección que ofrece Lucas' Mod Launcher, de Donut Team (llamada `EncryptionSupport`): los archivos del mod vienen revueltos, como una caja cerrada con llave, y solo el launcher oficial en PC tiene la llave y el mecanismo para abrir esa caja mientras el juego se ejecuta.

Este port para Android no tiene esa llave y no intentará romper ni saltarse el cifrado. Esa protección existe porque el autor la eligió, y respetarla es parte de respetar su trabajo. Sin la llave, el port simplemente no puede leer las misiones, los scripts ni los archivos del mod: no hay nada dentro de la caja que pueda abrir.

Así, cuando seleccionas un mod cifrado, el port detecta el cifrado, muestra un aviso breve y devuelve ese espacio de mod a Vanilla, en lugar de cerrarse o repetir el aviso en cada inicio. El otro espacio de mod, si usas uno, sigue funcionando.

Un ejemplo real: **Operation Think of the Children** es un mod cifrado y se rechaza exactamente así.

¿Qué puedes hacer?

- Usar mods distribuidos sin cifrado: la mayoría de los mods son así.
- Si un mod que te encanta está cifrado, pedir a su autor una versión sin cifrado para otras plataformas. Solo el autor puede decidirlo.

## Créditos

- Ports originales para consolas Nintendo Switch y PS Vita: [ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Base del port para Android: [Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Soporte nativo de mods en Android, correcciones del motor, gestión del almacenamiento y desarrollo continuo: este repositorio.

Gracias también a los autores de mods cuyo trabajo expone las piezas que faltan. Cada misión rota en Springfield enseña algo nuevo al motor.

## Contribuir

Las pruebas, los informes de errores y las contribuciones de código son bienvenidos.

Para un informe de error útil, incluye:

- Modelo del dispositivo y versión de Android
- Versión del APK
- Nombre y versión del mod
- Si Safe Frontend estaba activado
- Qué estabas haciendo cuando ocurrió el problema
- `gamelog.txt` de la misma sesión
- Una captura de pantalla o un vídeo, si es posible

Por favor, no subas recursos originales del juego ni archivos de mods con derechos de autor a menos que tengas derecho a compartirlos.
