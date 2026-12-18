@echo off
rem double click to generate rasp_app.zip

del /q rasp_boot_hpsub.zip
del /q rasp_app.zip

del /q hpsub\app\*.pyc
C:\"Program Files"\7-Zip\7z.exe a -tzip rasp_boot_hpsub.zip hpsub

cd hpsub
C:\"Program Files"\7-Zip\7z.exe a -tzip ..\rasp_app.zip app

