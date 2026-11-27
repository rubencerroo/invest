@echo off
rem Lanzador de la interfaz grafica.
rem
rem Existe para poder abrir el sistema con doble clic desde el Explorador. El
rem `cd /d "%~dp0"` es lo importante: la aplicacion busca data\invest.db en el
rem directorio actual, y sin esto abrirla desde otro sitio no encontraria nada.
cd /d "%~dp0"
if not exist "build\invest-gui.exe" (
  echo No se encuentra build\invest-gui.exe
  echo Compile primero con:  scripts\build.sh
  pause
  exit /b 1
)
start "" "build\invest-gui.exe"
