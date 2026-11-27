@echo off
rem Doble clic: visita guiada al inversor (solo lectura). Deja todo en logs\visita-*.zip
cd /d "%~dp0.."
python -c "import serial" 2>nul || python -m pip install pyserial
python scripts\probe_inverter.py visita %*
pause
