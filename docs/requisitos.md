# Matriz de aceptación

Las comprobaciones de sesión usan un servidor X11 virtual de 1648×928 con Xfwm4. No instalan el escritorio en el sistema anfitrión.

| Requisito | Archivo responsable | Gestor de ventanas | Estado | Prueba realizada | Resultado | Limitaciones |
|---|---|---|---|---|---|---|
| Compilar en C++20 con GTK 3 | `CMakeLists.txt` | Ambos | Implementado y verificado | Compilación CMake | Siete ejecutables | Un sistema de compilación probado |
| Iniciar sesión X11 | `src/session/session.cpp` | Xfwm4 | Implementado y verificado | `integration.session_smoke` | Shell, panel, dock y notificaciones publican sus nombres D-Bus | Sin gestor de login físico |
| Adquirir el gestor de ventanas | `src/wm/xfwm/xfwm_backend.cpp` | Xfwm4 | Implementado y verificado | `wm.backend_probe` y consulta de estado | Xfwm4 activo | Un perfil de distribución |
| Gestor alternativo independiente | `src/wm/muffin/muffin_backend.cpp` | Muffin | Bloqueado por dependencia externa | Búsqueda del ejecutable | Muffin ausente | No se certifica su compatibilidad |
| Fidelidad a la imagen | `resources/themes/dark/desktop.css` | Xfwm4 | Implementado sin verificar | Mediciones de píxeles y geometría | Coinciden las dimensiones y los anclajes principales | Falta comparación visual humana |
| Panel superior | `src/panel/panel.cpp` | Xfwm4 | Implementado y verificado | EWMH y framebuffer | 1648×48 en el origen; reloj e indicadores visibles | A escala 1× |
| Dock inferior | `src/dock/dock.cpp` | Xfwm4 | Implementado y verificado | EWMH y framebuffer | 432×72 en (608,856) | Personalización no probada exhaustivamente |
| Ejecutar programas externos | `src/session/session.cpp`, `src/common/xdg.cpp` | Xfwm4 | Implementado y verificado | Aplicación de autostart en perfil temporal | Se ejecutó el programa de prueba | No cubre todas las entradas del lanzador |
| Gestionar ventanas | `src/wm/common/x11_backend.cpp` | Xfwm4 | Implementado y verificado | Sonda con cliente X11 | Ventana gestionada | No cubre todos los gestos del dock |
| Mostrar información real | `src/services/`, `src/panel/panel_popovers.cpp` | Ambos | Implementado sin verificar | Lectura de adaptadores | Usan servicios del sistema | Sin prueba completa con hardware |
| Configurar componentes | `src/settings/settings.cpp` | Xfwm4 | Implementado sin verificar | Apertura del centro en sesión | Ventana de 900×600 | No se ejercitó cada ajuste |
| Persistir preferencias propias | `src/common/settings.cpp` | Xfwm4 | Implementado y verificado | Pruebas de esquema y consulta entre procesos | El CLI lee el gestor registrado por la sesión | No cubre migraciones |
| Gestionar servicios ausentes | `src/services/`, `src/settings/settings_system.cpp` | Ambos | Implementado sin verificar | Arranque en Xvfb | El escritorio se inicia | Faltan pruebas de desconexión de cada servicio |
| Controles funcionales | `src/settings/`, `src/panel/`, `src/dock/` | Ambos | Implementado sin verificar | Prueba de apertura y protocolo | Verificación parcial | Sin recorrido interactivo completo |
| Usar la pila permitida | `CMakeLists.txt` | Ambos | Implementado y verificado | Inspección de las dianas | GTK 3, gtkmm, Cairo y X11 | Aplica al código propio |
| Preservar configuraciones externas | `src/wm/`, `src/common/settings.cpp` | Ambos | Implementado sin verificar | Prueba con perfil temporal | Ajustes propios en `org.desktop.shell` | Sin auditoría de todas las escrituras |
| Superar las pruebas | `tests/` | Xfwm4 | Implementado y verificado | CTest | 34 pruebas unitarias y dos sondas | Muffin no ejercitado |
| Documentar instalación y arquitectura | `README.md`, `docs/architecture.md` | Ambos | Implementado y verificado | Inspección de archivos | Documentación disponible | Guía orientada a Debian y derivados |
| Distribuir un .deb | `CMakeLists.txt`, `packaging/debian/` | Ambos | Implementado y verificado | CPack y `dpkg-deb -I/-c` | Paquete amd64 con ejecutables, dependencias, scripts, sesión X11, servicios D-Bus y recursos | Sin instalación en máquina limpia |
| Entregar captura real | `docs/screenshots/stellar-desktop.png` | Xfwm4 | Implementado y verificado | Captura de la ventana raíz | PNG de 1648×928 | Xvfb |
| Identidad minimalista | `resources/`, `src/shell/shell.cpp` | Xfwm4 | Implementado sin verificar | Comprobación de valores iniciales | Sin iconos de escritorio por defecto | Valoración estética pendiente |
| Notificaciones | `src/notifications/notifications.cpp` | Xfwm4 | Implementado y verificado | Capacidades, información del servidor, emisión y cierre | Respuestas D-Bus válidas | Acciones e historial no probados de extremo a extremo |
| Atajos globales configurables | `src/platform/x11/` | Ambos | No implementado | Inspección | Sin registro de atajos | No hay combinaciones configuradas |
| Procesos separados para lanzador y servicios | `src/launcher/`, `src/services/` | Ambos | No implementado | Inspección de las dianas | El lanzador y los servicios se integran como bibliotecas | No siguen la separación de procesos nominal |
