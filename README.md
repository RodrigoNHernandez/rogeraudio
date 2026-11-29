# OverlapScope

Plugin VST3 de analisis (no modifica el audio, no es un EQ) que muestra donde se pisan en frecuencia
la pista donde esta insertado y otra pista elegida por sidechain. Visor inspirado en Voxengo SPAN.

## Como se lee

- **Curva celeste**: espectro de la pista donde esta el plugin. **Curva magenta**: espectro del sidechain.
- **Area bajo ambas curvas**: se pinta con un mapa de calor (azul -> amarillo -> rojo) segun la severidad de la colision.
- **Barra inferior**: severidad por frecuencia, de un vistazo.
- **Panel derecho**: las 5 zonas mas problematicas, rankeadas, con su nivel (LEVE / MODERADA / CRITICA) y la frecuencia del pico.
- Pasando el mouse sobre el grafico ves frecuencia, nivel de cada pista y % de colision.

## Como se calcula la severidad

1. FFT de 8192 puntos (ventana Hann) de cada fuente, suavizada a 1/N de octava y con compensacion de pendiente (como SPAN).
2. Por cada frecuencia se toma el **menor** de los dos niveles: solo hay conflicto si **ambas** estan fuertes.
3. Ese nivel se mide contra la referencia = el pico de la pista mas baja de las dos. La ventana la define **Sensibilidad** (dB).
4. Se penaliza si una esta mucho mas fuerte que la otra y se promedia en el tiempo (sube rapido, baja en ~1 s),
   asi un golpe aislado pesa menos que un choque sostenido.
5. Las zonas contiguas con severidad > 0.30 se agrupan, se rankean y se clasifican: pico >= 0.70 critica, >= 0.50 moderada, el resto leve.

Los umbrales estan en `Source/SpectrumEngine.cpp` (`computeSeverity` y `findZones`).

## Compilar

Requiere CMake 3.22+ y un compilador C++17. JUCE 8.0.6 se descarga solo.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

El VST3 queda en `build/OverlapScope_artefacts/Release/VST3/`. Sin instalar nada, tambien podes subir el repo a GitHub:
el workflow `.github/workflows/build.yml` compila para Windows y macOS y deja el plugin en *Actions -> Artifacts*.

Test offline del motor (senales sinteticas): `cmake -B build -DOVERLAPSCOPE_BUILD_TESTS=ON && cmake --build build --target EngineTest`.

### Instalar

- Windows: copiar `OverlapScope.vst3` a `C:\Program Files\Common Files\VST3`
- macOS: copiar a `~/Library/Audio/Plug-Ins/VST3` y, como el binario no esta firmado:
  `xattr -cr OverlapScope.vst3 && codesign --force --deep -s - OverlapScope.vst3`

## Sidechain en el host

La version actual recibe **una fuente de sidechain por vez** (es lo mas compatible entre hosts); para comparar con otra pista se cambia la fuente.

- **Cubase**: insertar el plugin en la pista, activar el boton de Side-Chain del plugin y elegir la pista origen
  (segun la version, desde el selector del plugin o desde los Sends de la pista origen).
- **Ableton Live (11 o superior)**: con el plugin cargado, desplegar la seccion de sidechain del dispositivo y elegir la pista en
  "Audio From" (opciones Pre FX / Post FX / Post Mixer).

## Licencia

JUCE se distribuye bajo AGPLv3 o licencia comercial. Si el plugin se va a vender o distribuir cerrado, hace falta licencia comercial de JUCE.
Cambia `COMPANY_NAME` y los codigos de plugin/fabricante en `CMakeLists.txt` antes de publicar.

## Ideas para proximas versiones

- Varios buses de sidechain (comparar con 2-4 pistas a la vez, segun soporte del host)
- Modo stereo / Mid-Side por separado
- Congelar y comparar capturas, y exportar el ranking de zonas
- Referencia de severidad por percentil en lugar de pico (mas robusta con picos aislados)
