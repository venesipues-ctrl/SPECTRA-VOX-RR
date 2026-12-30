# SPECTRA VOX R.R.

## Estado
- El procesamiento de audio (Source/Dsp.h) se probó con g++ en Linux: todas las pruebas pasaron.
- La parte JUCE (Source/Plugin.cpp) y la compilación para Windows todavía NO se han compilado ni probado.

## Compilar
1. Crea un repositorio nuevo en GitHub.
2. Sube TODO el contenido de esta carpeta, incluida la carpeta .github.
3. Abre la pestaña Actions y espera a que "Compilar VST3" termine en verde.
4. Descarga el artefacto SpectraVoxRR-VST3.
Si sale en rojo, copia el texto del error y envíalo.

## Instalar
Copia la carpeta SpectraVoxRR.vst3 completa en C:\Program Files\Common Files\VST3
y vuelve a buscar plugins en FL Studio o Waveform 14.

## Comprobar en cada DAW
- [ ] Carga en una pista mono y en una estéreo
- [ ] Al abrirlo, el sonido no cambia
- [ ] EQ ON/OFF solo afecta al EQ; BYPASS desactiva todo
- [ ] Denoiser y Noise Listen (finales de palabra, respiraciones, notas largas)
- [ ] Redimensionar desde la esquina, cerrar y reabrir el proyecto
- [ ] Automatización y presets
- [ ] 44,1 y 48 kHz (88,2 y 96 si tu interfaz lo permite)
- [ ] Consumo de CPU

Para que la detección de ruido aprenda, debe haber momentos sin voz por debajo de Threshold.
