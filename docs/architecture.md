# Arquitectura de Stellar Desktop

## Principios

- **C++20 + GTK 3.24/gtkmm 3 + X11**. Cairo se usa para dibujo propio y CSS de
  GTK para el estilo nativo de las superficies del escritorio.
- **Sin tecnologías excluidas**: no hay Qt, QML, GTK4, Python, Vala, Electron,
  HTML, JavaScript ni navegador embebido.
- **Un solo gestor de ventanas y un solo compositor**. Xfwm4 es el valor
  predeterminado; Muffin es una alternativa y nunca se inicia junto a Xfwm4.
- **Sin APIs inventadas**. Cada operación externa usa D-Bus, X11/EWMH, XRandR,
  Xfconf, GSettings, libwnck, libpulse o systemd-logind según su especificación
  publicada. Si una capacidad no existe, la interfaz la deshabilita.
- **Sin datos falsos ni controles decorativos**. Los indicadores reflejan el
  estado real; cuando un servicio no está disponible se informa explícitamente.

## Modelo de procesos

```
desktop-session  (Gtk::Application + hold, org.desktop.Session)
├── xfwm4 | muffin            gestor de ventanas seleccionado
├── agente PolicyKit          solo si existe y corresponde
├── desktop-notifications     org.freedesktop.Notifications
├── desktop-shell             org.desktop.Shell
├── desktop-panel             org.desktop.Panel
├── desktop-dock              org.desktop.Dock
└── aplicaciones XDG autostart
```

`desktop-services` es una biblioteca enlazada dentro de cada proceso de
interfaz, no un demonio aparte. El menú de aplicaciones (`src/launcher`) también
se instancia dentro de `desktop-panel` y `desktop-dock`. Estas dos decisiones
evitan procesos extra sin perder funcionalidad y se documentan aquí como
desviaciones deliberadas del reparto nominal de componentes.

## Bibliotecas internas

| Biblioteca | Contenido |
| --- | --- |
| `desktop-common` | Registro, rutas XDG, ajustes GSettings, tema/paleta, iconos, geometría, reloj, descubrimiento XDG y utilidades de interfaz (`confirm`, `alert`, `countdown`, `human_bytes`, menús). |
| `desktop-x11` | Integración X11 centralizada: EWMH, XID, detección de WM, compositor, struts, estados, escritorios, XRandR y geometría de monitores. |
| `desktop-wm` | Abstracción `WmBackend`, implementaciones Xfwm4 y Muffin, detección de binarios/versiones y fábrica. |
| `desktop-services` | Audio (libpulse), energía (UPower/logind/ppd), pantalla (XRandR), red (NetworkManager), Bluetooth (BlueZ), aplicaciones y entrada. |
| `desktop-ui` | Shell, panel, dock, lanzador, notificaciones y centro de configuración. |

## Arranque de sesión

`src/session/session.cpp` aplica el orden del apartado 19 del pliego:

1. Comprueba que `GDK_BACKEND`/X11 está disponible.
2. Prepara `XDG_CURRENT_DESKTOP=Stellar`, `XDG_SESSION_DESKTOP=stellar`,
   `DESKTOP_SESSION=stellar`, `XDG_SESSION_TYPE=x11` y el idioma configurado.
3. Carga las preferencias GSettings propias.
4. Detecta el gestor seleccionado (`wm-selected`).
5. Comprueba binario, versión y compatibilidad. Si Muffin ya está marcado como
   incompatible, selecciona Xfwm4; un resultado desconocido no equivale a
   una incompatibilidad demostrada.
6. Inicia el WM con `--replace`.
7. Confirma la adquisición mediante `_NET_SUPPORTING_WM_CHECK` y el nombre EWMH.
8. Comprueba el estado del compositor sin iniciar uno propio.
9. Lanza el agente PolicyKit solo si está disponible.
10. No se inicia un proceso `desktop-services`: cada componente de interfaz
    inicializa los adaptadores de servicio que utiliza.
11. Inicia `desktop-notifications` y espera su nombre D-Bus.
12. Inicia `desktop-shell` y espera `org.desktop.Shell`.
13. Inicia `desktop-panel` y espera `org.desktop.Panel`.
14. Inicia `desktop-dock` y espera `org.desktop.Dock`.
15. Ejecuta los archivos `.desktop` de autostart XDG aplicables.

La sincronización usa sondeos de nombres D-Bus, propiedades X11 y eventos del
bucle GLib; los retardos fijos no son el mecanismo de sincronización. Los hijos
se lanzan con `g_spawn_async` + `g_child_watch` y solo se supervisan procesos de
esta sesión. Las recuperaciones están acotadas: Muffin puede volver a Xfwm4 y un
fallo de Xfwm4 termina la sesión de forma ordenada.

## Integración con los gestores de ventanas

`src/wm/wm_backend.hpp` define la interfaz común: disponibilidad, versión,
inicio, adquisición, ajustes verificables y observación de ventanas/escritorio.

- **Xfwm4** (`src/wm/xfwm/xfwm_backend.cpp`): ajustes vía Xfconf, pero solo se
  exponen tras comprobar que la propiedad existe.
- **Muffin** (`src/wm/muffin/muffin_backend.cpp`): ajustes vía GSettings de
  Muffin, también verificados. Su compatibilidad se almacena en
  `wm-muffin-compatibility` con los valores `unverified`, `compatible` o
  `incompatible`.
- **Fábrica** (`src/wm/factory.cpp`): orden de detección estable y lectura de la
  preferencia persistida.

El cambio de gestor se guarda para el próximo inicio; la interfaz muestra el
mensaje exacto «El cambio de gestor de ventanas se aplicará la próxima vez que
inicies sesión.» con los botones Cancelar, Aplicar y Cerrar sesión ahora.

## Superficies X11

- `desktop-shell` crea una ventana de escritorio por monitor con propiedades
  EWMH de escritorio, sin iconos por defecto. Los iconos usan `Gtk::IconView`
  (selección múltiple y goma elástica nativas), DnD, portapapeles, renombrado,
  papelera, propiedades, rejilla, ordenación y posiciones persistidas.
- `desktop-panel` es una ventana tipo dock de 48 px, siempre visible, con
  strut superior y sin decoración. Sus menús son popovers anclados; el menú de
  energía y las confirmaciones usan superficies emergentes sin decorar.
- `desktop-dock` es una ventana tipo dock de 432×72 centrada, con radio superior
  de 28–30 px, esquinas inferiores apoyadas en el borde y strut inferior. La
  papelera ocupa la ranura final tras el separador.
- Las regiones reservadas solo se aplican cuando el borde del monitor coincide
  con el borde de la pantalla raíz, limitación inherente a `_NET_WM_STRUT`.

## IPC y servicios

| Interfaz | Uso |
| --- | --- |
| `org.desktop.Session` en `/org/desktop/Session` | `GetState`, `Logout`, `Reboot`, `Shutdown`, `Suspend`, `Hibernate`, `Lock`, `SelectWindowManager`. |
| `org.desktop.Settings` | Servicio D-Bus que activa el Centro de Configuración. |
| `org.freedesktop.Notifications` | `Notify`, `CloseNotification`, `GetCapabilities`, `GetServerInformation`, señales `NotificationClosed` y `ActionInvoked`. |
| `org.desktop.Notifications` | Historial de la sesión, agrupación y borrado. |
| NetworkManager | Estado, escaneo, conexión, olvido de redes y direcciones IP. |
| systemd-logind / UPower | Suspensión, hibernación, reinicio, apagado, batería, brillo y perfiles de energía. |
| libpulse | Salidas, entradas, silencio, volumen por dispositivo y por aplicación. |
| Xfconf / GSettings del WM | Ajustes específicos solo tras verificar su existencia. |

## Persistencia

`resources/schemas/org.desktop.shell.gschema.xml` define todas las claves
propias: tema, tipografía, color de acento, fondo, panel, dock, favoritos,
anclajes, escritorio, notificaciones, reloj, sesión, entrada, idioma, fecha,
gestor de ventanas y compatibilidad de Muffin. No se guardan contraseñas ni
estados temporales. Los valores se validan antes de aplicarse y las claves
desconocidas no se escriben.

## Pruebas

- Unitarias con GoogleTest y backend GSettings en memoria.
- Integración real con Xvfb, D-Bus, Xfwm4, xdotool, xwininfo y xprop.
- Sonda de gestores de ventanas con átomos EWMH y clientes X11 reales.
- Sonda visual que captura la raíz y mide geometría, colores, esquinas y
  elementos renderizados.
- Empaquetado `.deb` con CPack, `dpkg-shlibdeps` y scripts de mantenimiento.
