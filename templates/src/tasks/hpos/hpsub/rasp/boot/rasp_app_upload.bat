@echo off
echo "uploading..."
"C:\Program Files (x86)\Portable PuTTY\pscp" -pw test -load delphi rasp_app.zip 10.20.46.2:/opt/minipc/rasp
echo "updating digital sign ..."
"C:\Program Files (x86)\Portable PuTTY\plink" -pw test -load delphi "cd /opt/minipc/rasp; date +'%%Y-%%m-%%d %%H:%%M:%%S' > ./rasp_app.md5; md5sum rasp_app.zip >> ./rasp_app.md5"
"C:\Program Files (x86)\Portable PuTTY\plink" -pw test -load delphi "cd /opt/minipc/rasp; cat rasp_app.md5"
pause
