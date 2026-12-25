# Cómo compilar este VLC (Windows 64 bits)

VLC 3.0.24 con cambios propios. Se compila en la VM Debian y se usa en Windows como carpeta portable o con un instalador.

Este archivo reemplaza a `LEER.txt` para compilar el programa completo. El procedimiento de `LEER.txt` (`build.sh` con `-z`) sólo genera `libvlc.dll` y `libvlccore.dll`: no compila `vlc.exe` ni la interfaz.

## Qué cambia respecto del VLC oficial

| Cambio | Dónde |
|---|---|
| El web server no pide contraseña | `modules/lua/libs/httpd.c`, `src/network/httpd.c` |
| Interfaz web nueva (vlc-remote-angular) | `share/lua/http` |
| La ventana About muestra "(2x + thumbnails)" | `modules/gui/qt/dialogs/help.cpp` (`ABOUT_VERSION`) |
| El botón "Continuar" queda visible más tiempo | `modules/gui/qt/main_interface.cpp` (`resumeTimer->setInterval`) |
| Mantener apretado el botón izquierdo sobre el video reproduce a 2x; al soltar vuelve a la velocidad anterior | `modules/gui/qt/managers/hold_speed.cpp` y `.hpp` |
| Thumbnails al pasar el mouse por la barra de tiempo | `modules/gui/qt/managers/thumbnailer.cpp` y `.hpp`, `util/timetooltip.*`, `util/input_slider.*` |

La interfaz web original se reemplazó por [vlc-remote](https://github.com/inflamus/vlc-remote) (Angular). Del original quedan `favicon.ico`, `custom.lua` y `requests/`, que es la API y la usan también otros controles remotos; vlc-remote trae sus propios `requests/*.json`, equivalentes pero más viejos, y no se usan. El código está en `js/vlcapp.js`, que se usa sin minificar. Si se agregan o sacan archivos, hay que actualizar la lista en `share/Makefile.am`.

Para ajustar el 2x: `HOLD_RATE` (velocidad) y `HOLD_DELAY` (milisegundos hasta que se activa).

Si se agregan archivos nuevos a la interfaz, hay que listarlos en `modules/gui/qt/Makefile.am` y en `po/POTFILES.in`.

## Resumen rápido

Con la VM ya preparada, después de cambiar código en Windows:

```bash
ssh rodrigoq@vlc
cd ~/build
./fuentes.sh && ./build-release.sh && ./portable.sh
```

Queda en `C:\Users\Admin\Code\vlc\build\vlc-3.0.24\vlc.exe`. Cerrar antes el VLC del portable: si está abierto, no se puede sobrescribir.

Para armar también el instalador: `./instalador.sh` (después de `portable.sh`; no recompila).

## Preparar todo desde cero

### 1. Requisitos de la VM

- Debian 12 con el share de Windows montado en `/var/www/code`, y acceso a Internet para bajar herramientas y librerías.
- Unos 15 GB libres.
- Paquetes (son los que tiene la VM actual):

```bash
sudo apt install build-essential autoconf automake autopoint libtool libtool-bin pkg-config \
  gettext bison flex gperf nasm yasm cmake ant git python3 python3-mako python3-setuptools \
  g++-mingw-w64-x86-64 gcc-mingw-w64-x86-64 mingw-w64-tools help2man texinfo \
  libltdl-dev p7zip-full dos2unix unzip zip wget curl zstd wine \
  nsis gcc-mingw-w64-i686
```

Si no anda la red:

```bash
sudo ip addr flush dev enp0s3
sudo ip addr flush dev enp0s8
sudo systemctl restart networking
```

### 2. Sacar los scripts de este archivo

Los scripts están al final. Este comando los crea en `~/build`:

```bash
mkdir -p ~/build && cd ~/build
awk '/^### .*\.sh$/{f=$2;next} /^```/{p=!p&&f!="";if(!p)f="";next} p{print>f}' /var/www/code/vlc/LEER.md
chmod +x *.sh
```

### 3. Compilar

```bash
cd ~/build
./fuentes.sh         # copia los fuentes del share a ~/vlc
./preparar.sh        # herramientas y librerías precompiladas; una vez por versión
./build-release.sh   # compila todo; tiene que decir "release ok: 360 plugins"
./portable.sh        # arma el portable y lo copia al share
./instalador.sh      # opcional: arma el instalador y lo copia al share
```

Tiempos medidos en la VM actual (11 núcleos, 31 GB de RAM):

| Paso | Primera vez | Después de cambiar un par de archivos |
|---|---|---|
| `fuentes.sh` | 22 s | 8 s |
| `preparar.sh` | 2 min | no hace falta |
| `build-release.sh` | 7 min | 30 s |
| `portable.sh` | 10 s | 10 s |
| `instalador.sh` | 1 min | 1 min |

### 4. En Windows (opcional)

Genera el índice de plugins, para que VLC arranque más rápido:

```bat
cd C:\Users\Admin\Code\vlc\build\vlc-3.0.24
vlc-cache-gen.exe C:\Users\Admin\Code\vlc\build\vlc-3.0.24\plugins
```

Hay que repetirlo si se mueve la carpeta o se cambian plugins.

## Pasar a una versión nueva de VLC

1. En Windows, bajar los tags y crear un branch desde el tag nuevo: `git fetch upstream --tags` (`upstream` es el repo oficial; si falta: `git remote add upstream https://github.com/videolan/vlc.git`) y `git checkout -b no-password-http-server-X.Y.Z X.Y.Z`.
2. Traer los cambios propios con `git cherry-pick` de los commits del branch anterior, o mergeando los archivos de la tabla de arriba.
3. En la VM, mirar qué hay en `~/vlc` y `~/build` antes de borrar. Después borrar `~/vlc` y, dentro de `~/build`, las carpetas `extras`, `contrib`, `release`, `portable-out` e `instalador-out`.
4. Volver a sacar los scripts de este archivo y repetir el paso 3 de la sección anterior.

`preparar.sh` busca solo las librerías que corresponden a cada versión. Si aparecen errores `undefined reference`, ver "Problemas conocidos".

## Para tener en cuenta

- **Portable:** guarda la configuración en su carpeta `portable` y no toca la del VLC instalado. Recompilar no la borra. Si se borra esa carpeta, VLC pasa a usar `%APPDATA%\vlc`.
- **No mezclar:** usar la carpeta completa, no DLL sueltas de distintas compilaciones. `libqt_plugin.dll`, `libvlc.dll` y `libvlccore.dll` de la raíz del repo son de compilaciones anteriores.
- **Git:** `build/` está ignorado por `.gitignore`. Los `.dll`, `.7z` y `.zip` de la raíz no se copian a la VM.
- **Web server:** no pide contraseña, así que cualquiera que llegue al puerto puede controlar VLC. No exponerlo fuera de la red local.
- **Contraseña fija en `src/network/httpd.c`:** tiene que ser `xstrdup("a")`, no `"a"`. Se libera con `free()` y, con el literal, VLC termina con error `0xC0000374` al cerrarse con el web server activo.
- **Tamaño de `vlc.exe`:** pesa unos 120 KB y el oficial 1 MB, porque el oficial incluye Breakpad (envía informes de fallos a VideoLAN) y la firma digital. No falta nada para reproducir.
- **Sin firma:** Windows puede mostrar un aviso de SmartScreen si la carpeta se copia a otra computadora.
- **No incluye** `axvlc.dll` (ActiveX para navegadores) ni instalador.
- **Instalador:** usa el script NSIS del oficial y queda en `build\vlc-3.0.24-win64-patched.exe`. Se instala encima del VLC que haya y conserva la configuración de `%APPDATA%\vlc`. No está firmado, así que Windows avisa "editor desconocido". No incluye el plugin ActiveX, que está en otro repositorio (npapi-vlc).
- **Idioma:** se compila sólo en inglés (`--disable-nls`). El selector de idioma sigue apareciendo en las preferencias, pero no tiene efecto. Para volver a incluir los idiomas: en `build-release.sh`, sacar `--disable-nls` y el bloque que borra `release` si tiene idiomas; en `portable.sh`, sacar la línea que borra `locale`. Después borrar `~/build/release` y compilar de nuevo.
- **Blu-ray:** ya no hace falta `--disable-bluray` ni Java, porque las librerías vienen compiladas.
- **Thumbnails:** sólo para archivos locales. No probado: pantalla completa y 4K.

## Problemas conocidos

- **`undefined reference to ...`:** las librerías de VideoLAN se compilan con un mingw-w64 más nuevo que el de Debian 12. `mkcompat.sh` agrega los símbolos que faltan. Si aparece uno nuevo, sumarlo ahí, volver a ejecutarlo y repetir `build-release.sh`.
- **Cambió `configure.ac` o las opciones de `configure`:** borrar `~/build/release` y compilar de nuevo.
- **Se borró un archivo en Windows:** `fuentes.sh` no lo borra en `~/vlc`; hay que borrarlo a mano.
- **Ver sólo los errores:** `./build-release.sh 2>&1 | tee build.log`, y después `grep -E "error:|undefined reference|\*\*\* \[" build.log`.

## Scripts

### fuentes.sh

```bash
#!/bin/bash
# Copia los fuentes del share de Windows a ../vlc (la primera vez o para actualizar cambios).
set -e
SHARE=${SHARE:-/var/www/code/vlc}
D=$(realpath ..)
tar -C "$(dirname $SHARE)" --warning=no-file-changed --anchored --no-wildcards-match-slash \
    --exclude='vlc/build' --exclude='vlc/*.7z' --exclude='vlc/*.zip' --exclude='vlc/*.tar' --exclude='vlc/*.dll' \
    -cf - vlc | tar -C "$D" -xf -
echo "fuentes ok: $D/vlc"
```

### preparar.sh

```bash
#!/bin/bash
# Herramientas, librerías precompiladas de VideoLAN (contribs) y configure. Una sola vez por versión.
set -e
T=x86_64-w64-mingw32; B=$PWD; V=$(realpath ../vlc); J=$(nproc)
mkdir -p extras/tools && cd extras/tools
$V/extras/tools/bootstrap && make -j$J
export PATH=$B/extras/tools/build/bin:$B/contrib/$T/bin:$PATH
# El commit más reciente que tenga librerías publicadas (los commits propios no las tienen)
URL=https://artifacts.videolan.org/vlc-3.0/win64/vlc-contrib-$T; SHA=
for s in $(cd $V && git rev-list -30 HEAD -- extras/tools contrib extras/ci extras/package/win32); do
  if curl -sfIL -o /dev/null $URL-$s.tar.zst; then SHA=$s; break; fi
done
[ -n "$SHA" ] || { echo "ERROR: no se encontraron librerías publicadas en $URL"; exit 1; }
mkdir -p $B/contrib/contrib-win64 && cd $B/contrib/contrib-win64
$V/contrib/bootstrap --host=$T --prefix=../$T
make prebuilt PREBUILT_URL="$URL-$SHA.tar.zst"
make .luac
cd $V && ./bootstrap
cd $B && ./mkcompat.sh
echo "preparar ok"
```

### mkcompat.sh

```bash
#!/bin/bash
# Los contribs oficiales se compilan con un mingw-w64 mas nuevo que el de Debian 12.
# Agrega los simbolos que faltan, inyectados via un libmsvcrt.a propio en el dir de los contribs.
# Lo llama preparar.sh. Se puede volver a ejecutar sin problema.
set -e
L=$PWD/contrib/x86_64-w64-mingw32/lib; T=x86_64-w64-mingw32; D=$PWD/compat-shim
mkdir -p $D; cd $D; rm -f *
one(){ cat > $1.c; $T-gcc -O2 -c $1.c -o $1.o; }
H='#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/timeb.h>
#undef stat64
#undef fstat64
#undef stat64i32
#undef ftime64
#undef __daylight
#undef __timezone'
one stat64    <<< "$H
int stat64(const char *p, struct _stat64 *s) { return _stat64(p, s); }"
one fstat64   <<< "$H
int fstat64(int f, struct _stat64 *s) { return _fstat64(f, s); }"
one stat64i32 <<< "$H
int stat64i32(const char *p, struct _stat64i32 *s) { return _stat64i32(p, s); }"
one ftime64   <<< "$H
void ftime64(struct __timeb64 *t) { _ftime64(t); }"
one i_fseeko64 <<< "$H
int (*__imp_fseeko64)(FILE *, _off64_t, int) = fseeko64;"
one i_ftello64 <<< "$H
_off64_t (*__imp_ftello64)(FILE *) = ftello64;"
one i_mbrtowc <<< "$H
size_t (*__imp_mbrtowc)(wchar_t *, const char *, size_t, mbstate_t *) = mbrtowc;"
one i_wcrtomb <<< "$H
size_t (*__imp_wcrtomb)(char *, wchar_t, mbstate_t *) = wcrtomb;"
one i_set_errno <<< "$H
extern errno_t __cdecl _set_errno(int); errno_t (__cdecl *__imp__set_errno)(int) = _set_errno;"
one i_daylight <<< "extern int *__imp__daylight; int *__daylight(void) { return __imp__daylight; } int *(*__imp___daylight)(void) = __daylight;"
one fstat64i32 <<< "$H
#undef fstat64i32
int fstat64i32(int f, struct _stat64i32 *s) { return _fstat64i32(f, s); }"
one i_mbrlen <<< "$H
size_t (*__imp_mbrlen)(const char *, size_t, mbstate_t *) = mbrlen;"
one i_argc <<< "$H
#undef __p___argc
int *__cdecl __p___argc(void) { return &__argc; }
int *(__cdecl *__imp___p___argc)(void) = __p___argc;"
one i_timezone <<< "extern long *__imp__timezone; long *__timezone(void) { return __imp__timezone; } long *(*__imp___timezone)(void) = __timezone;"
$T-ar rcs $L/libmingwcompat.a *.o
echo "GROUP ( /usr/$T/lib/libmsvcrt.a $L/libmingwcompat.a /usr/$T/lib/libmingwex.a )" > $L/libmsvcrt.a
# alias sin el tag de ABI [abi:cxx11]
N=_ZNK7libebml10EbmlStringcvRKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE
printf '.text\n.globl %sEv\n%sEv:\n jmp %sB5cxx11Ev\n' $N $N $N > ebmlalias.s
$T-as ebmlalias.s -o ebmlalias.o; $T-ar rs $L/libebml.a ebmlalias.o
printf 'LIBRARY XmlLite.dll\nEXPORTS\nCreateXmlReader\nCreateXmlReaderInputWithEncodingCodePage\nCreateXmlReaderInputWithEncodingName\nCreateXmlWriter\nCreateXmlWriterOutputWithEncodingCodePage\nCreateXmlWriterOutputWithEncodingName\n' > xmllite.def
$T-dlltool -d xmllite.def -l $L/libxmllite.a
echo compat ok
```

### build-release.sh

```bash
#!/bin/bash
# Release completo de VLC win64 (Qt, skins, lua/http), sólo en inglés. Resultado: release/vlc-X.Y.Z
# Si ya se compiló antes, sólo recompila lo que cambió.
B=$PWD; V=$(realpath ../vlc)
export PATH=$B/extras/tools/build/bin:$B/contrib/x86_64-w64-mingw32/bin:$PATH
export PKG_CONFIG=x86_64-w64-mingw32-pkg-config
F="-D__MSVCRT_VERSION__=0x700 -D_WIN32_WINNT=0x0502 -DWINVER=0x0502"
export CPPFLAGS="$F" CFLAGS="$F -g" CXXFLAGS="$F -g"
if grep -qs "define ENABLE_NLS 1" release/config.h; then
  echo "release/ estaba configurado con idiomas: se borra y se compila de nuevo"; rm -rf release
fi
mkdir -p release && cd release || exit 1
if [ ! -f config.status ]; then
  $V/extras/package/win32/configure.sh --host=x86_64-w64-mingw32 --with-contrib=../contrib/x86_64-w64-mingw32 \
    --enable-qt --enable-skins2 --enable-update-check --enable-dvdread --enable-caca --disable-nls || { echo "ERROR en configure"; exit 1; }
fi
make -k -j$(nproc) || { echo "ERROR en make"; exit 1; }
rm -rf _win32/share/vlc/lua/http vlc-*/lua/http   # para que no queden archivos de una interfaz web anterior
make package-win-common || { echo "ERROR en package"; exit 1; }
echo "release ok: $(find vlc-*/plugins -name '*.dll' | wc -l) plugins"
```

### portable.sh

```bash
#!/bin/bash
# Quita símbolos de debug y sdk, agrega la carpeta "portable" y lo deja en el share de Windows.
# Uso: ./portable.sh [destino]
DEST=${1:-/var/www/code/vlc/build}
V=$(basename $(ls -d release/vlc-*/ | head -1)); B=$PWD
rm -rf portable-out && mkdir portable-out && cp -r release/$V portable-out/ && cd portable-out/$V || exit 1
rm -rf sdk; mkdir portable
find . \( -name '*.dll' -o -name '*.exe' \) -print0 | xargs -0 -P$(nproc) -n8 x86_64-w64-mingw32-strip --strip-all || exit 1
cd .. && rm -f ../$V-portable.7z && 7z a -mx=3 ../$V-portable.7z $V >/dev/null || exit 1
rm -rf "$DEST/$V/locale" "$DEST/$V/lua/http"   # restos de una compilación anterior
mkdir -p "$DEST" && cp -r $V "$DEST/" || { echo "ERROR al copiar (¿VLC abierto?)"; exit 1; }
echo "portable ok: $DEST/$V"
```

### instalador.sh

```bash
#!/bin/bash
# Arma el instalador de Windows (NSIS, el mismo script del oficial) con los binarios que dejó portable.sh.
# No compila VLC. Uso: ./instalador.sh [destino]
DEST=${1:-/var/www/code/vlc/build}
V=$(basename $(ls -d release/vlc-*/ | head -1)); B=$PWD; N=$(realpath ../vlc)/extras/package/win32/NSIS
[ -f portable-out/$V/vlc.exe ] || { echo "ERROR: primero correr ./portable.sh"; exit 1; }
rm -rf instalador-out && mkdir instalador-out && cp -r portable-out/$V instalador-out/ && cd instalador-out/$V || exit 1
rmdir portable || exit 1   # con esa carpeta la configuración no iría a %APPDATA%\vlc
mkdir NSIS && cp $N/nsProcess.nsh $N/vlc_branding.bmp NSIS/ && cp -r $N/languages $N/helpers . || exit 1
i686-w64-mingw32-gcc $N/nsProcess/nsProcess.c $N/nsProcess/pluginapi.c -shared -o NSIS/nsProcess.dll \
  -lole32 -static-libgcc -D_UNICODE=1 -DUNICODE=1 && i686-w64-mingw32-strip NSIS/nsProcess.dll || exit 1
(cd $B/release && ./config.status -q extras/package/win32/NSIS/vlc.win32.nsi) || exit 1   # por si cambió el .nsi.in
# Sin ActiveX (axvlc.dll sale de otro repo, npapi-vlc) y con "-patched" en el nombre
sed -e '/^!define INSTALL_ACTIVEX/d' -e '/OutFile/s/-win64\.exe/-win64-patched.exe/' \
  $B/release/extras/package/win32/NSIS/vlc.win32.nsi > vlc.win32.nsi
makensis -V2 vlc.win32.nsi || { echo "ERROR en makensis"; exit 1; }
cp ../$V-win64-patched.exe "$DEST/" || { echo "ERROR al copiar"; exit 1; }
echo "instalador ok: $DEST/$V-win64-patched.exe"
```
