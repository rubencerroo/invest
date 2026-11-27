# Listas de universo

Ficheros de texto plano, un ticker por linea, `#` para comentarios. Se cargan con:

    build/invest.exe fetch --file universo/sp500.txt
    build/invest.exe facts --file universo/sp500.txt
    build/invest.exe profile --file universo/sp500.txt

- `sp500.txt`  — componentes del S&P 500. Son las empresas que el modelo puntua
  con el factor completo (valoracion, calidad, momentum, volatilidad, crecimiento),
  porque de todas ellas hay cuentas trimestrales en la SEC.

- `etf.txt`    — fondos cotizados. NO se puntuan con el mismo modelo: un ETF no
  tiene ROIC ni margen operativo, y meterlo en el mismo ranking de percentiles que
  una empresa no significa nada. Se tratan como nucleo de la cartera y se evaluan
  por coste, diversificacion, comportamiento y volatilidad.
