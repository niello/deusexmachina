@echo off
rem Regenerates the solution with the last used settings in this console, without questions, and opens it unless
rem it's already open. Opens the generator window instead if the project was never generated. Takes the same
rem arguments as configure.cmd. Pauses only on failure, so that the error stays visible.
setlocal
set PY=
where /q py && set PY=py -3
if not defined PY where /q python && set PY=python
if not defined PY (
	echo Python 3 was not found. Install it from https://www.python.org/downloads/ and run this again.
	pause
	exit /b 1
)
%PY% "%~dp0configure.py" --regenerate %*
if errorlevel 1 (
	pause
	exit /b 1
)
