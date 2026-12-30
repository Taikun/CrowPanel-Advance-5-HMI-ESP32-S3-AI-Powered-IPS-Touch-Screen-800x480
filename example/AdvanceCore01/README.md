# Core01 en CrowPanel Advance 5

Interfaz táctil de 800×480 para ESP32-S3, flash de 16 MB y PSRAM OPI de 8 MB.
Arranca en **Resumen**. Los datos se consultan cada **diez minutos** y las pestañas
solo cambian por interacción del usuario. La imagen y el táctil están girados 180°
para la posición de montaje probada.

## Funciones

- Resumen de CPU, RAM, disco raíz, temperatura, tiempo encendido y Docker.
- Alarmas de Core01 y Home Assistant destacadas en la franja superior; tocar el
  aviso abre sus detalles. Los avisos no fuerzan cambios de pestaña.
- Los diez dispositivos de Home Assistant con menos batería, ordenados por carga.
- Botón Actualizar para una consulta manual; no hay rotación de páginas ni animaciones.
- Conexión de red en segundo plano, manteniendo la respuesta del táctil.

El servicio `server/` es compatible con el panel e-paper de Core01. Si ya está
instalado, se reutiliza el mismo endpoint: no hay que desplegar otra copia.

## Configuración privada

Copiar `panel_config.example.h` a `panel_config.h` y completar la URL LAN y el token
del endpoint. Las IP de ejemplo pertenecen a la red de documentación y deben sustituirse.
El token de Home Assistant permanece en el servidor; el LCD solo conoce el del puente.

La Wi-Fi se reutiliza desde NVS con `WiFi.begin()` sin parámetros. Si hace falta
configurar otra red, se puede enviar por USB una línea `W` seguida de un objeto JSON
con campos `ssid` y `password`. El programa confirma el resultado sin imprimir sus
valores y guarda la configuración mediante el controlador Wi-Fi. Se rechazan solicitudes
durante una consulta en curso y valores inválidos. No incluir datos reales en scripts,
registros ni commits. La contraseña Wi-Fi no se incorpora al firmware.

Los archivos de configuración real, `.env`, respaldos, registros y binarios quedan
excluidos de Git. Los binarios configurados contienen el token del puente y son privados;
esta versión publica fuentes y plantillas, sin binarios ni credenciales.

## Compilar

Arduino CLI con `esp32:esp32@3.3.7`, ESP32S3 Dev Module, flash 16 MB, PSRAM OPI y
USB CDC desactivado para el adaptador UART CH340. Adafruit GFX y BusIO ya están
incluidos en `libraries/` del repositorio. Instalar Arduino_JSON 0.2.0:

```powershell
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.7 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install Arduino_JSON@0.2.0
Copy-Item panel_config.example.h panel_config.h
# Completar el archivo privado antes de compilar.
.\build.ps1
```

`build.ps1` admite `-ConfigFile`, `-ArduinoCli` y `-ArduinoJsonLibrary` para entornos
con herramientas o librerías en otra ubicación. El resultado queda en `build/`.

## Cargar conservando la configuración

Antes de cargar, hacer un respaldo completo e identificar la partición de aplicación
activa. No asumir el mismo offset para todos los Advance. El equipo probado usa
`ota_0` en **0x310000**, de 3 MB; este valor no es una recomendación universal.

```powershell
python -m esptool --chip esp32s3 --port COM4 read-flash 0 ALL advance-backup.bin
.\flash.ps1 -Port COM4 -AppOffset 0x310000 -BackupPath .\advance-backup.bin
```

El script comprueba que existe un respaldo de 16 MB, que el offset indicado es una
partición de aplicación en su tabla y que el binario cabe. El usuario debe confirmar
que esa aplicación es la activa. La carga sustituye únicamente esa aplicación y
conserva NVS, tabla de particiones y bootloader. No usar un borrado completo ni subir
el respaldo a GitHub.

## Placa y estabilidad RGB

En la placa probada responden 0x18 (PCA9557), 0x51 (RTC) y 0x5D (GT911), en
SDA=15/SCL=16. P1 del expansor activa la iluminación y P2 resetea el táctil. El código
también contempla 0x30 como alternativa, pero nunca espera indefinidamente una dirección
inexistente. El número serigrafiado de revisión no se ha confirmado visualmente.

Se dibuja directamente en dos fotogramas del controlador, en PSRAM, y el anterior
solo se reutiliza después de confirmar el intercambio. La transferencia al LCD se
realiza mediante DMA directo, a un reloj de píxel de 8 MHz, sin recopia continua
desde PSRAM a búferes internos por interrupciones. No se repinta toda la pantalla
cada pocos segundos: se actualiza al recibir datos, cambiar de vista o interactuar.
El aviso `RGB_SWAP_TIMEOUT` evita reutilizar un fotograma que podría seguir en uso.

## Servicio de Core01

Python 3 sin dependencias externas. El colector consulta recursos, sensores y Docker
cada minuto; el LCD lo lee cada diez minutos. El endpoint de lectura `/status` exige
Bearer token y rechaza métricas del colector de más de tres minutos. La HTTP API usa
un usuario dinámico sin acceso a Docker; la consulta Docker queda en el colector.

Instalar los módulos Python en `/opt/core01-panel/` y las unidades en
`/etc/systemd/system/`. Preparar `/etc/core01-panel.env` y
`/etc/core01-panel-collector.env` desde las plantillas. El token de HA se guarda en el
archivo indicado por `HA_TOKEN_FILE`, solo en el servidor. Configuraciones y token:
propietario root y permisos 600. El token del puente debe tener al menos 32 caracteres
y coincidir con `panel_config.h`.

```sh
sudo systemd-analyze verify /etc/systemd/system/core01-panel*.service /etc/systemd/system/core01-panel-collector.timer
sudo systemctl daemon-reload
sudo systemctl start core01-panel-collector.service
sudo systemctl enable --now core01-panel-collector.timer core01-panel.service
python3 -m unittest discover -s server -p test_panel_sources.py -v
```

Las alarmas incluyen umbrales configurables de recursos, salud de contenedores,
servicios que se detienen tras observarlos activos, entidades alert y paneles de HA
disparados y sensores binarios de las clases configuradas. Los trabajos ya detenidos
al iniciar el colector no generan falsos avisos. Las baterías usan sensores battery
en %, descartan lecturas no válidas y agrupan por dispositivo conservando la más baja.
El endpoint del puente usa HTTP en la LAN; HA puede usar HTTP local o HTTPS validado.

## Verificación y diagnóstico

UART a 115200 baudios informa del estado del LCD, táctil, red, HTTP y vistas.
`1`, `2`, `3` seleccionan vistas; `u` solicita una lectura. `d` exporta el búfer RGB565
para diagnóstico local y pausa la interfaz durante la transferencia. `P` seguido de
una frecuencia en Hz y salto de línea permite ajustar temporalmente el reloj RGB
entre 8 y 21 MHz para diagnóstico; al reiniciar vuelve al perfil de 8 MHz.
No registra tokens
ni contraseñas. Las nueve pruebas del servidor cubren baterías y reglas de alarmas.

Referencias: [RGB LCD de ESP-IDF 5.5.2](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-reference/peripherals/lcd/rgb_lcd.html)
y [API REST de Home Assistant](https://developers.home-assistant.io/docs/api/rest/).
