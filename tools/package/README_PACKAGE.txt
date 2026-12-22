LOKI Studio @VERSION@ for Windows 10/11 (64-bit)
================================================

Nothing has to be installed. Python, gnuplot and the LOKI programs are inside.

Start
-----
1. Right-click the downloaded zip > Properties > tick "Unblock" > OK
   (if the box is there).
2. Extract the whole zip, e.g. to C:\LOKI_Studio. Do not start it from inside
   the zip.
3. Double-click "LOKI Studio.exe". The page opens in your web browser.
   If Windows shows "Windows protected your PC": More info > Run anyway. The
   program is not signed, so Windows does not know its author.
4. Click a program, then Run. The settings are ready for the sample data.

"Quit" at the top right ends the program. Closing the browser tab does not.

Your data
---------
C:\Users\<you>\LOKI_WS is created at the first start:
  INPUT\    put your data here (the samples are here too)
  OUTPUT\   plots, protocols, CSV files
Deleting or replacing the program folder does not touch this directory.
To use another directory, create loki_studio.local.json next to
"LOKI Studio.exe":
  { "workspace": "D:/data/LOKI_WS" }

GNSS
----
There is no GNSS sample. In the GNSS program choose the station and the day and
click "Download data" (internet needed), then Run.

Licences: licenses\THIRD_PARTY.txt
LOKI source code: https://github.com/mel105/loki, commit @COMMIT@
