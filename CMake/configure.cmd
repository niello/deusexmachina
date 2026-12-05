@echo off
rem Opens the project generator window and passes all arguments to configure.py. Needs Python 3.8 or newer.
rem Without arguments, it generates the engine project.
setlocal
set ARGS="%~dp0configure.py" %*

rem Windowless Python first, so that no console stays behind the window
where /q pyw && (start "" pyw -3 %ARGS% & exit /b 0)
where /q pythonw && (start "" pythonw %ARGS% & exit /b 0)
where /q python && (python %ARGS% & exit /b)

echo Python 3 was not found. Install it from https://www.python.org/downloads/ and run this again.
pause
