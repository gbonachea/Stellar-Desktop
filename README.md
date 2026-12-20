# Stellar Desktop

Entorno de escritorio X11 ligero, nativo y propio, escrito en **C++20** con
**GTK 3.24 / gtkmm 3**. Reproduce la identidad visual de la referencia
(panel superior de 32 px, dock inferior de 432×72, paleta lavanda oscura) sin
usar Qt, QML, GTK4, Python, Vala, Electron, HTML, JavaScript ni motores web.

El gestor de ventanas predeterminado es **Xfwm4**. **Muffin** se ofrece como
alternativa únicamente cuando está instalado y supera la comprobación de
compatibilidad X11; el escritorio nunca ejecuta dos gestores de ventanas ni un
compositor propio.

![Captura de Stellar Desktop](docs/screenshots/stellar-desktop.png)

## Componentes

| Binario | Función |
| --- | --- |
| `stellar-session` | Supervisor de sesión: verifica X11, prepara el entorno, inicia y vigila el WM, el compositor, PolicyKit, servicios, notificaciones, shell, panel, dock y autostart. |
| `stellar-shell` | Superficie de escritorio EWMH, fondo por monitor, iconos opcionales, selección, portapapeles, arrastrar y soltar y menús contextuales. |
| `stellar-panel` | Panel superior: logotipo, reloj, fecha, red, volumen, batería, energía, calendario y menús. |
| `stellar-dock` | Dock: lanzador, aplicaciones ancladas, ventanas abiertas, indicadores y papelera. |
| `stellar-settings` | Centro de configuración de 900×600 con barra lateral de 220 px. |
| `stellar-accounts` | Aplicación independiente de Stellar para administrar usuarios locales mediante AccountsService y PolicyKit. |
| `stellar-notifications` | Servidor `org.freedesktop.Notifications` con historial de sesión. |
| `stellar-ctl` | Utilidad de línea de órdenes para consultar el estado y controlar la sesión. |

El menú de aplicaciones está integrado en el panel y el dock; no se inicia un
proceso `desktop-launcher` independiente. El código del lanzador vive en
`src/launcher/` y se comparte como parte de `desktop-ui`.

## Requisitos

Compilación (Ubuntu 24.04 y derivados):

```sh
sudo apt install build-essential cmake pkg-config \
    libgtkmm-3.0-dev libgtk-3-dev libcairomm-1.0-dev \
    libglibmm-2.4-dev libwnck-3-dev libx11-dev libxrandr-dev \
    libxfixes-dev libxfconf-0-dev libpulse-dev libdbus-1-dev \
    libgtest-dev libcrypt-dev
```

Ejecución:

- Servidor X11 real (Xorg, Xephyr o Xvfb).
- `xfwm4` para la sesión instalada y `xsecurelock` para bloquearla.
- `dbus` de sesión y `dconf-gsettings-backend` (o cualquier backend GSettings).
- Opcionales: `upower`, `network-manager`, `power-profiles-daemon`,
  PolicyKit, PulseAudio o `pipewire-pulse`, `xscreensaver`/`xdg-screensaver`.

## Compilar

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j"$(nproc)"
```

Las banderas `-Wall -Wextra -Wpedantic` están activas en todas las dianas.

## Ejecutar

**Vista previa en una ventana, sin instalar Stellar:** desde una sesión gráfica,
ejecuta `./scripts/vista-previa.sh` o `./scripts/vista-previa.sh 1648x928`.
El script compila el proyecto y abre Xephyr con Xfwm4 y preferencias temporales.
Al cerrar la ventana se descartan los cambios de la vista previa. Requiere Xephyr
(`xserver-xephyr` en Debian/Ubuntu), Xfwm4 y las dependencias de compilación.

En un servidor X11 dedicado, sin otro escritorio activo y con bus de sesión:

```sh
PATH="$PWD/build:$PATH" GSETTINGS_SCHEMA_DIR="$PWD/build/schemas" ./build/stellar-session
```

Para probarlo en un display virtual sin tocar la sesión real:

```sh
bash tests/integration/session_smoke.sh "$PWD/build" "$PWD"
```

En LightDM o SDDM se ofrece una sola sesión X11, **Stellar Desktop**. La entrada
ejecuta `stellar-session-wrapper` con Xfwm4 y fija
`XDG_CURRENT_DESKTOP=Stellar`, `XDG_SESSION_DESKTOP=stellar` y
`XDG_SESSION_TYPE=x11`.

El paquete usa Xfwm4 en la sesión instalada. El backend de Muffin se conserva
en el código para futuras pruebas de compatibilidad.

## Instalar

```sh
sudo cmake --install build
```

El esquema se instala en `share/glib-2.0/schemas` bajo el prefijo configurado
en CMake. Para una instalación manual, recompila ese directorio con
`glib-compile-schemas`. El paquete Debian usa el prefijo `/usr`.

## Empaquetar (.deb)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j"$(nproc)"
cpack --config build/CPackConfig.cmake -B build/packages
```

El paquete `stellar-desktop` calcula sus dependencias de biblioteca con
`dpkg-shlibdeps`, recompila los esquemas en `postinst`/`postrm` y declara como
recomendados los servicios externos opcionales.

## Pruebas

En **Configuración → Dock** se puede elegir el borde inferior, izquierdo o
derecho. En los laterales siempre ocupa toda la altura disponible, con
aplicaciones arriba y papelera abajo; abajo conserva el estilo flotante. El autoocultamiento y
ocultamiento inteligente se aplican únicamente al dock inferior. En X11 la
reserva de espacio lateral depende de que el borde seleccionado coincida con
un borde exterior del escritorio virtual; un borde entre monitores no puede
reservarse mediante los struts EWMH estándar.

```sh
ctest --test-dir build --output-on-failure
```

- **Unitarias** (`tests/unit`): geometría y struts EWMH, reloj, paleta y
  utilidades de color, valores por defecto y persistencia GSettings, categorías
  y búsqueda XDG, fábrica de gestores de ventanas.
- **Integración** (`tests/integration`): arranca una sesión real en Xvfb +
  D-Bus, comprueba nombres D-Bus, adquisición de Xfwm4, geometría del panel,
  dock y escritorio, propiedades EWMH y struts, autostart XDG, protocolo de
  notificaciones, píxeles renderizados, captura de pantalla y cierre de sesión.
- **WM** (`tests/wm`): verifica que Xfwm4 anuncia los átomos EWMH necesarios y
  gestiona clientes X11 reales. Muffin se prueba solo si está instalado.
- **Visual** (`tests/visual`): mide el framebuffer raíz (panel de 48 px, borde
  inferior, logotipo, reloj, fecha, indicadores, dock centrado de 432×72,
  esquinas superiores redondeadas y opacidad inferior).

Se genera además una captura real en
`docs/screenshots/stellar-desktop.png`.

## Configuración

El logotipo del panel superior abre **Cuentas de usuario** (`stellar-accounts`),
una aplicación propia, independiente del Centro de configuración. Permite crear
cuentas locales, editar el nombre completo, establecer una contraseña, cambiar
entre administrador y estándar y eliminar una cuenta conservando sus archivos.
AccountsService comprueba la autorización mediante PolicyKit. La vista previa
aislada no tiene acceso al bus del sistema y no permite modificar cuentas reales.

En **Centro de configuración → Apariencia → Tema de iconos** puedes elegir
**Serene** (incluido y predeterminado), el tema del sistema u otro tema GTK
instalado. Para añadir uno solo para tu usuario, instala su carpeta con
`index.theme` en `~/.local/share/icons/` y vuelve a abrir el centro. La elección
se guarda para Stellar y no cambia el tema de otras sesiones.

Toda la preferencia propia se guarda con GSettings bajo el esquema
`org.desktop.shell` (`resources/schemas/org.desktop.shell.gschema.xml`). Los
ajustes específicos del WM se aplican con Xfconf o los esquemas de Muffin solo
después de verificar que la propiedad o clave existe. Stellar no sobrescribe
configuraciones de otros escritorios.

## Limitaciones conocidas

- **Muffin**: no está instalado en el entorno de verificación. El backend
  existe, pero su compatibilidad X11 independiente permanece en estado
  `Bloqueado por dependencia externa` hasta probarlo en una máquina con Muffin.
- **Verificación visual**: la fidelidad se comprueba con mediciones de píxeles
  y geometría EWMH sobre una captura real, no con una comparación perceptual
  automática contra la imagen de referencia. La captura está en
  `docs/screenshots/`.
- **Atajos globales**: no se registran atajos X11 globales; no hay ninguna
  combinación configurada en el esquema.
- **Servicios externos**: audio, red, Bluetooth, energía y brillo dependen de
  los servicios del sistema. La interfaz deshabilita lo que no esté disponible
  y muestra el motivo, pero esas rutas no se ejercitan en Xvfb.
- **Sesión real**: las operaciones destructivas (reinicio, apagado, suspensión,
  hibernación, bloqueo) no se ejecutan en las pruebas automatizadas; se
  delegan en systemd-logind y en el bloqueador X11 del sistema.

## Documentación

- [`docs/architecture.md`](docs/architecture.md): arquitectura, arranque, IPC y
  decisiones de diseño.
- [`docs/requisitos.md`](docs/requisitos.md): matriz final de requisitos con
  estado, prueba y limitaciones.

## Licencia

GPL-2.0-or-later. Consulta [`LICENSE`](LICENSE).
