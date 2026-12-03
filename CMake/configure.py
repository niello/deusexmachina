#!/usr/bin/env python3
#
# Generates a Visual Studio solution for the DEM engine, its tools or a game based on it, with options picked
# in a window. Standard library only, Python 3.8+. Falls back to text mode without tkinter or with --cli.
#
#   configure.py                                         engine solution
#   configure.py --tools                                 tools solution
#   configure.py --source <game> --title "My Game" --lists-script <game>/cmake/update_source_lists.py
#
import argparse
import glob
import json
import os
import queue
import shutil
import subprocess
import sys
import threading
import traceback

if sys.version_info < (3, 8):
	sys.exit("Python 3.8 or newer is required")

ENGINE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE_LISTS_SCRIPT = os.path.join(ENGINE_DIR, "CMake", "update_source_lists.py")  # covers engine and tools
IS_WINDOWS = os.name == "nt"
NO_WINDOW = 0x08000000 if IS_WINDOWS else 0  # CREATE_NO_WINDOW: child consoles don't flash under pythonw
NEW_CONSOLE = 0x00000010 if IS_WINDOWS else 0
SETTINGS_FILE_NAME = "configure-last.json"

VS_GENERATORS = {
	18: ("2026", "Visual Studio 18 2026"),
	17: ("2022", "Visual Studio 17 2022"),
	16: ("2019", "Visual Studio 16 2019"),
	15: ("2017", "Visual Studio 15 2017"),
}
DEFAULT_VS = 17
ARCHS = {"x64": "x64", "Win32": "x86"}  # CMake platform -> short name
DEFAULT_ARCH = "x64"
ON_OFF = ("ON", "OFF")

# Values are passed to CMake as is. Defaults must match the CMake code. An option without "values" is a path.
ENGINE_OPTIONS = {
	"DEM_RENDER_DEBUG": {
		"label": "Render API debugging",
		"values": ON_OFF,
		"default": "ON",
		"tip": "Enables the D3D11 debug layer, debug object names and GPU event markers.\n"
		       "Useful with RenderDoc / PIX and for D3D validation messages. Slower rendering.",
	},
	"DEM_ASAN": {
		"label": "Address sanitizer (ASan)",
		"values": ON_OFF,
		"default": "OFF",
		"min_vs": (16, 9),
		"tip": "Builds the engine, its dependencies and the game with /fsanitize=address\n"
		       "to catch memory errors at runtime. Much slower. Requires Visual Studio 2019 16.9+.",
	},
	"DEM_CPU_ARCH": {
		"label": "CPU instruction set",
		"values": ("SSE2", "AVX", "AVX2"),
		"default": "SSE2",
		"tip": "Instructions the compiler may use everywhere. Newer sets give faster math, but the game\n"
		       "won't run on older CPUs: it crashes at start without a message.\n"
		       "SSE2: any x64 CPU. AVX: Intel Sandy Bridge / AMD Bulldozer (2011) and newer.\n"
		       "AVX2: Intel Haswell (2013) / AMD Excavator (2015) and newer, nearly all current gaming PCs.",
	},
}
TOOLS_OPTIONS = {
	"FBX_SDK_PATH": {
		"label": "FBX SDK folder",
		"default": "",
		"tip": "Leave empty to use the newest FBX SDK installed in Program Files\\Autodesk.\n"
		       "For x86, versions 2020.3.4 and newer are skipped because they don't support it.",
	},
}


def normalize(spec, value):
	"""Returns the value as passed to CMake, or None if the option doesn't accept it."""
	if "values" not in spec:
		return str(value).strip()
	value = str(value).strip().upper()
	return value if value in spec["values"] else None


def version_tuple(text):
	parts = []
	for part in str(text).split("."):
		if not part.isdigit():
			break
		parts.append(int(part))
	return tuple(parts)


def run_quiet(cmd):
	try:
		return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW,
		                      check=True).stdout.decode("utf-8", "replace")
	except (OSError, subprocess.CalledProcessError):
		return None


def parse_json(text):
	try:
		return json.loads(text) if text else None
	except ValueError:
		return None


# ---------------------------------------------------------------------------------------------------------------------
# Environment detection
# ---------------------------------------------------------------------------------------------------------------------

def detect_vs_installs():
	"""Returns {major: install} for Visual Studio installations with the C++ toolset, newest instance per major."""
	program_files = os.environ.get("ProgramFiles(x86)") or os.environ.get("ProgramFiles") or ""
	vswhere = os.path.join(program_files, "Microsoft Visual Studio", "Installer", "vswhere.exe")
	if not os.path.isfile(vswhere):
		return {}
	instances = parse_json(run_quiet([vswhere, "-all", "-prerelease", "-products", "*", "-format", "json", "-utf8",
	                                  "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"])) or []
	installs = {}
	for inst in instances:
		version = version_tuple(inst.get("installationVersion", ""))
		if not version or version[0] not in VS_GENERATORS or version <= installs.get(version[0], {}).get("version", ()):
			continue
		path = inst.get("installationPath", "")
		installs[version[0]] = {
			"version": version,
			"name": inst.get("displayName") or "Visual Studio " + VS_GENERATORS[version[0]][0],
			"cmake": os.path.join(path, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake", "CMake", "bin", "cmake.exe"),
		}
	return installs


class Environment:
	def __init__(self):
		self.vs_installs = detect_vs_installs()
		self.cmakes = []  # (path, version, generators), the one from PATH first, then ones bundled with VS
		for path in [shutil.which("cmake")] + [i["cmake"] for _, i in sorted(self.vs_installs.items(), reverse=True)]:
			caps = parse_json(run_quiet([path, "-E", "capabilities"])) if path and os.path.isfile(path) else None
			if caps:
				self.cmakes.append((path, caps["version"]["string"], {g["name"] for g in caps.get("generators", [])}))

		# Installed VS versions some CMake can generate for, or all VS versions it can if none is detected. Never empty.
		known = [m for m in sorted(VS_GENERATORS, reverse=True) if self.find_cmake(m)]
		self.vs_choices = [m for m in known if m in self.vs_installs] or known or [DEFAULT_VS]

	def find_cmake(self, vs_major):
		"""Returns (path, version) of the first CMake supporting this Visual Studio, or None."""
		generator = VS_GENERATORS[vs_major][1]
		return next(((path, version) for path, version, generators in self.cmakes if generator in generators), None)

	def vs_label(self, vs_major):
		if vs_major in self.vs_installs:
			return self.vs_installs[vs_major]["name"]
		return "Visual Studio {} (not detected)".format(VS_GENERATORS[vs_major][0])

	def option_supported(self, spec, vs_major):
		version = self.vs_installs[vs_major]["version"] if vs_major in self.vs_installs else (vs_major,)
		return version >= spec.get("min_vs", ())


# ---------------------------------------------------------------------------------------------------------------------
# Settings and generation
# ---------------------------------------------------------------------------------------------------------------------

class Settings:
	def __init__(self, env, options):
		self.vs = env.vs_choices[0]
		self.arch = DEFAULT_ARCH
		self.build_dir = ""  # empty means derived from VS version and architecture
		self.options = {name: spec["default"] for name, spec in options.items()}
		self.update_lists = True
		self.open_after = True

	def load(self, path, env, options):
		try:
			with open(path, encoding="utf-8") as f:
				data = json.load(f)
		except (OSError, ValueError):
			return
		if data.get("vs") in env.vs_choices:
			self.vs = data["vs"]
		if data.get("arch") in ARCHS:
			self.arch = data["arch"]
		self.build_dir = data.get("build_dir") or ""
		for name, value in data.get("options", {}).items():
			value = normalize(options[name], value) if name in options else None
			if value is not None:
				self.options[name] = value
		self.update_lists = bool(data.get("update_lists", self.update_lists))
		self.open_after = bool(data.get("open_after", self.open_after))

	def save(self, path):
		try:
			os.makedirs(os.path.dirname(path), exist_ok=True)
			with open(path, "w", encoding="utf-8") as f:
				json.dump(self.__dict__, f, indent="\t")
		except OSError:
			pass


def default_build_dir(build_root, vs_major, arch):
	return os.path.join(build_root, "vs{}-{}".format(VS_GENERATORS[vs_major][0], ARCHS[arch]))


def cache_conflict(build_dir, source_dir, generator, arch):
	"""Describes why an existing build folder can't be reused with these settings, or returns None."""
	cache = {}
	try:
		with open(os.path.join(build_dir, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
			for line in f:
				key, sep, value = line.rstrip("\n").partition("=")
				if sep:
					cache[key.split(":")[0]] = value
	except OSError:
		return None
	reasons = []
	if cache.get("CMAKE_GENERATOR") != generator:
		reasons.append("generator is {}".format(cache.get("CMAKE_GENERATOR")))
	if cache.get("CMAKE_GENERATOR_PLATFORM", "") != arch:
		reasons.append("architecture is {}".format(cache.get("CMAKE_GENERATOR_PLATFORM") or "default"))
	home = cache.get("CMAKE_HOME_DIRECTORY")
	if home and os.path.normcase(os.path.abspath(home)) != os.path.normcase(source_dir):
		reasons.append("it was generated for {}".format(home))
	return "; ".join(reasons) or None


def python_for_children():
	"""Console Python, even if we run under pythonw, so that children have working stdout."""
	exe = sys.executable
	console = os.path.join(os.path.dirname(exe), "python.exe")
	return console if os.path.basename(exe).lower() == "pythonw.exe" and os.path.isfile(console) else exe


def build_steps(args, env, settings, build_dir):
	"""Returns a list of (description, command)."""
	steps = []
	if settings.update_lists:
		for script in [ENGINE_LISTS_SCRIPT] + args.lists_script:
			steps.append(("Updating source lists: " + script, [python_for_children(), "-u", script]))
	generator = VS_GENERATORS[settings.vs][1]
	cmake = env.find_cmake(settings.vs)
	cmd = [cmake[0] if cmake else "cmake", "-G", generator, "-A", settings.arch, "-S", args.source, "-B", build_dir]
	for name, spec in args.options.items():
		value = settings.options[name] if env.option_supported(spec, settings.vs) else spec["default"]
		cmd += ["-D", name + "=" + value]
	steps.append(("Generating {} {}".format(generator, settings.arch), cmd))
	return steps


def run_steps(steps, emit):
	"""Runs steps in order, calling emit(line) for each output line as soon as it appears. Returns success."""
	env = dict(os.environ, PYTHONUNBUFFERED="1", PYTHONIOENCODING="utf-8")
	for description, cmd in steps:
		emit("> " + description)
		emit("  " + subprocess.list2cmdline(cmd))
		try:
			proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, creationflags=NO_WINDOW)
		except OSError as e:
			emit("Failed to start: {}".format(e))
			return False
		for raw in iter(proc.stdout.readline, b""):
			emit(raw.decode("utf-8", "replace").rstrip("\r\n"))
		if proc.wait() != 0:
			emit("Failed with exit code {}".format(proc.returncode))
			return False
	return True


def find_solution(build_dir):
	found = glob.glob(os.path.join(build_dir, "*.sln*"))
	return found[0] if found else None


def solution_is_open(solution):
	"""Visual Studio registers open solutions in the COM Running Object Table."""
	import ctypes

	def call(obj, index, *args):
		method = ctypes.cast(obj, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents[index]
		return ctypes.WINFUNCTYPE(ctypes.c_long, *[ctypes.c_void_p] * (len(args) + 1))(method)(obj, *args)

	rot, moniker = ctypes.c_void_p(), ctypes.c_void_p()
	try:
		ole32 = ctypes.oledll.ole32
		ole32.CoInitialize(None)
		ole32.GetRunningObjectTable(0, ctypes.byref(rot))
		ole32.CreateFileMoniker(ctypes.c_wchar_p(solution), ctypes.byref(moniker))
		return call(rot, 5, moniker) == 0  # IRunningObjectTable::IsRunning
	except OSError:
		return False
	finally:
		for obj in (moniker, rot):
			if obj:
				call(obj, 2)  # Release


def open_solution(build_dir, emit):
	solution = find_solution(build_dir)
	if not solution or not IS_WINDOWS:
		return
	if solution_is_open(solution):
		emit("Already open in Visual Studio: " + solution)
	else:
		os.startfile(solution)


# ---------------------------------------------------------------------------------------------------------------------
# Text mode
# ---------------------------------------------------------------------------------------------------------------------

def run_cli(args, env, settings, settings_path):
	sys.stdout.reconfigure(errors="replace")
	build_dir = settings.build_dir or default_build_dir(args.build_root, settings.vs, settings.arch)
	cmake = env.find_cmake(settings.vs)
	rows = [
		("Visual Studio", env.vs_label(settings.vs)),
		("Architecture", "{} ({})".format(ARCHS[settings.arch], settings.arch)),
		("Build folder", build_dir),
	]
	for name, spec in args.options.items():
		supported = env.option_supported(spec, settings.vs)
		rows.append((spec["label"], (settings.options[name] or "auto") if supported else "unsupported"))
	rows.append(("CMake", cmake[0] if cmake else "not found"))
	width = max(len(label) for label, _ in rows) + 2
	print(args.title)
	for label, value in rows:
		print("  " + (label + ":").ljust(width) + value)
	print("Change any of these with --vs, --arch, --build-dir, -D NAME=VALUE")

	interactive = sys.stdin is not None and sys.stdin.isatty() and not args.yes
	if interactive and input("Generate? [Y/n] ").strip().lower() not in ("", "y", "yes"):
		return 1

	conflict = cache_conflict(build_dir, args.source, VS_GENERATORS[settings.vs][1], settings.arch)
	if conflict:
		print("Existing build folder can't be reused: " + conflict)
		if not (args.clean or (interactive and input("Delete it and continue? [y/N] ").strip().lower() in ("y", "yes"))):
			print("Use --clean or another --build-dir")
			return 1
		shutil.rmtree(build_dir)

	ok = run_steps(build_steps(args, env, settings, build_dir), print)
	print("Done" if ok else "FAILED")
	if ok:
		settings.save(settings_path)
		if settings.open_after and args.open:
			open_solution(build_dir, print)
	return 0 if ok else 1


# ---------------------------------------------------------------------------------------------------------------------
# Window
# ---------------------------------------------------------------------------------------------------------------------

def run_gui(args, env, settings, settings_path, tk, ttk, filedialog, messagebox):
	if IS_WINDOWS:
		try:
			import ctypes
			ctypes.windll.shcore.SetProcessDpiAwareness(1)  # crisp text on scaled displays
		except Exception:
			pass

	class Tooltip:
		def __init__(self, widget, text):
			self.widget, self.text, self.window = widget, text, None
			widget.bind("<Enter>", self.show, add="+")
			widget.bind("<Leave>", self.hide, add="+")

		def show(self, _event=None):
			if self.window:
				return
			x = self.widget.winfo_rootx() + 16
			y = self.widget.winfo_rooty() + self.widget.winfo_height() + 4
			self.window = tk.Toplevel(self.widget)
			self.window.wm_overrideredirect(True)
			self.window.wm_geometry("+{}+{}".format(x, y))
			tk.Label(self.window, text=self.text, justify="left", background="#ffffe0", relief="solid",
			         borderwidth=1, padx=6, pady=4).pack()

		def hide(self, _event=None):
			if self.window:
				self.window.destroy()
				self.window = None

	root = tk.Tk()
	root.title(args.title + " - generate project")
	root.minsize(560, 480)
	pad = {"padx": 8, "pady": 4}
	state = {"running": False, "build_dir_auto": not settings.build_dir}

	def add_browse_button(parent, row, var, on_pick=None):
		def browse():
			chosen = filedialog.askdirectory(initialdir=var.get() or args.build_root, mustexist=False)
			if chosen:
				var.set(os.path.normpath(chosen))
				if on_pick:
					on_pick()
		ttk.Button(parent, text="...", width=3, command=browse).grid(row=row, column=2, **pad)

	frame = ttk.LabelFrame(root, text="Project")
	frame.pack(fill="x", padx=10, pady=(10, 4))
	frame.columnconfigure(1, weight=1)

	vs_labels = [env.vs_label(m) for m in env.vs_choices]
	vs_var = tk.StringVar(value=env.vs_label(settings.vs))
	ttk.Label(frame, text="Visual Studio:").grid(row=0, column=0, sticky="w", **pad)
	vs_combo = ttk.Combobox(frame, textvariable=vs_var, values=vs_labels, state="readonly")
	vs_combo.grid(row=0, column=1, columnspan=2, sticky="ew", **pad)
	Tooltip(vs_combo, "Installed Visual Studio versions with the C++ toolset. The newest is preselected.")

	arch_var = tk.StringVar(value=settings.arch)
	ttk.Label(frame, text="Architecture:").grid(row=1, column=0, sticky="w", **pad)
	arch_frame = ttk.Frame(frame)
	arch_frame.grid(row=1, column=1, columnspan=2, sticky="w", **pad)
	for arch, short in ARCHS.items():
		label = short if arch == short else "{} ({})".format(short, arch)
		ttk.Radiobutton(arch_frame, text=label, value=arch, variable=arch_var).pack(side="left", padx=(0, 12))

	build_var = tk.StringVar(value=settings.build_dir or default_build_dir(args.build_root, settings.vs, settings.arch))
	ttk.Label(frame, text="Build folder:").grid(row=2, column=0, sticky="w", **pad)
	build_entry = ttk.Entry(frame, textvariable=build_var)
	build_entry.grid(row=2, column=1, sticky="ew", **pad)
	Tooltip(build_entry, "Named after Visual Studio version and architecture unless you change it.\n"
	                     "Each combination gets its own folder, so switching never breaks an existing one.")

	opt_frame = ttk.LabelFrame(root, text=args.options_title)
	opt_frame.pack(fill="x", padx=10, pady=4)
	opt_frame.columnconfigure(1, weight=1)
	option_vars, option_widgets = {}, {}
	for row, (name, spec) in enumerate(args.options.items()):
		var = tk.StringVar(value=settings.options[name])
		values = spec.get("values")
		if values == ON_OFF:
			widget = ttk.Checkbutton(opt_frame, text=spec["label"], variable=var, onvalue="ON", offvalue="OFF")
			widget.grid(row=row, column=0, columnspan=3, sticky="w", **pad)
		else:
			ttk.Label(opt_frame, text=spec["label"] + ":").grid(row=row, column=0, sticky="w", **pad)
			if values:
				widget = ttk.Combobox(opt_frame, textvariable=var, values=values, state="readonly", width=8)
				widget.grid(row=row, column=1, sticky="w", **pad)
			else:
				widget = ttk.Entry(opt_frame, textvariable=var)
				widget.grid(row=row, column=1, sticky="ew", **pad)
				add_browse_button(opt_frame, row, var)
		Tooltip(widget, spec["tip"])
		option_vars[name], option_widgets[name] = var, widget

	act_frame = ttk.Frame(root)
	act_frame.pack(fill="x", padx=10, pady=4)
	update_var = tk.BooleanVar(value=settings.update_lists)
	update_check = ttk.Checkbutton(act_frame, text="Update source lists", variable=update_var)
	update_check.pack(side="left")
	Tooltip(update_check, "Rescan source folders and rewrite src.cmake lists before generating.\n"
	                      "Needed after adding, removing or renaming source files.")
	open_var = tk.BooleanVar(value=settings.open_after)
	ttk.Checkbutton(act_frame, text="Open solution when done", variable=open_var).pack(side="left", padx=12)

	btn_frame = ttk.Frame(root)
	btn_frame.pack(fill="x", padx=10, pady=4)
	generate_btn = ttk.Button(btn_frame, text="Generate", default="active")
	generate_btn.pack(side="left")
	open_btn = ttk.Button(btn_frame, text="Open solution")
	open_btn.pack(side="left", padx=8)
	status_var = tk.StringVar()
	status_label = ttk.Label(btn_frame, textvariable=status_var)
	status_label.pack(side="left", padx=8)

	log_frame = ttk.LabelFrame(root, text="Output")
	log_frame.pack(fill="both", expand=True, padx=10, pady=(4, 10))
	log = tk.Text(log_frame, height=14, wrap="none", state="disabled", font=("Consolas", 9) if IS_WINDOWS else "TkFixedFont")
	scroll = ttk.Scrollbar(log_frame, command=log.yview)
	log.configure(yscrollcommand=scroll.set)
	scroll.pack(side="right", fill="y")
	log.pack(fill="both", expand=True)

	def log_line(text):
		log.configure(state="normal")
		log.insert("end", text + "\n")
		log.see("end")
		log.configure(state="disabled")

	def set_status(text, color=""):
		status_var.set(text)
		status_label.configure(foreground=color)

	def selected_vs():
		return env.vs_choices[vs_labels.index(vs_var.get())]

	def current_build_dir():
		return os.path.abspath(build_var.get().strip() or default_build_dir(args.build_root, selected_vs(), arch_var.get()))

	no_cmake = "No CMake supporting this Visual Studio found. Install CMake and add it to PATH."

	def refresh(*_):
		if state["build_dir_auto"]:
			build_var.set(default_build_dir(args.build_root, selected_vs(), arch_var.get()))
		idle = not state["running"]
		for name, spec in args.options.items():
			enabled = idle and env.option_supported(spec, selected_vs())
			option_widgets[name].state(["!disabled"] if enabled else ["disabled"])
		open_btn.state(["!disabled"] if idle and find_solution(current_build_dir()) else ["disabled"])
		generate_btn.state(["!disabled"] if idle else ["disabled"])
		if idle and not env.find_cmake(selected_vs()):
			set_status(no_cmake, "red")
		elif idle and status_var.get() == no_cmake:
			set_status("")

	def on_build_dir_edit(*_):
		state["build_dir_auto"] = False
		refresh()

	def collect():
		settings.vs = selected_vs()
		settings.arch = arch_var.get()
		settings.build_dir = "" if state["build_dir_auto"] else build_var.get().strip()
		settings.options = {name: normalize(args.options[name], var.get()) for name, var in option_vars.items()}
		settings.update_lists = update_var.get()
		settings.open_after = open_var.get()

	def generate():
		if state["running"]:
			return
		collect()
		build_dir = current_build_dir()
		conflict = cache_conflict(build_dir, args.source, VS_GENERATORS[settings.vs][1], settings.arch)
		if conflict:
			if not messagebox.askyesno("Build folder in use", "The folder\n{}\nwas generated with other settings: {}.\n\n"
			                           "Delete it and generate again?".format(build_dir, conflict), icon="warning"):
				return
			try:
				shutil.rmtree(build_dir)
			except OSError as e:
				messagebox.showerror("Can't delete folder", str(e) + "\n\nClose Visual Studio if it has this solution open.")
				return

		# Tk widgets must only be touched from this thread, so the worker passes lines through a queue
		steps = build_steps(args, env, settings, build_dir)
		events = queue.Queue()

		def worker():
			try:
				ok = run_steps(steps, events.put)
			except Exception:
				events.put(traceback.format_exc())
				ok = False
			events.put(ok)

		def poll():
			try:
				while True:
					item = events.get_nowait()
					if isinstance(item, bool):
						finish(item)
						return
					log_line(item)
			except queue.Empty:
				root.after(30, poll)

		def finish(ok):
			state["running"] = False
			set_status("Done" if ok else "Failed, see output", "green" if ok else "red")
			if ok:
				settings.save(settings_path)
				if settings.open_after:
					open_solution(build_dir, log_line)
			refresh()

		state["running"] = True
		set_status("Working...")
		log.configure(state="normal")
		log.delete("1.0", "end")
		log.configure(state="disabled")
		refresh()
		threading.Thread(target=worker, daemon=True).start()
		poll()

	add_browse_button(frame, 2, build_var, on_build_dir_edit)
	generate_btn.configure(command=generate)
	open_btn.configure(command=lambda: open_solution(current_build_dir(), log_line))
	vs_combo.bind("<<ComboboxSelected>>", refresh)
	arch_var.trace_add("write", refresh)
	build_entry.bind("<KeyRelease>", on_build_dir_edit)
	root.bind("<Return>", lambda _e: generate())

	refresh()
	cmake = env.find_cmake(settings.vs)
	if cmake:
		log_line("CMake {1} at {0}".format(*cmake))
	# Launched via "start" from a console the window may appear minimized or behind it
	root.after(50, lambda: (root.deiconify(), root.lift(), root.focus_force()))
	root.mainloop()
	return 0


# ---------------------------------------------------------------------------------------------------------------------

def parse_args():
	parser = argparse.ArgumentParser(description="Generate a Visual Studio solution for DEM, its tools or a game.")
	parser.add_argument("--tools", action="store_true", help="generate the tools solution")
	parser.add_argument("--source", help="folder with the top-level CMakeLists.txt, default is the engine")
	parser.add_argument("--build-root", help="folder for build folders, default <source>/build")
	parser.add_argument("--lists-script", action="append", default=[],
	                    help="project's own source list update script, run after the engine's one (repeatable)")
	parser.add_argument("--title", help="project name for the window title")
	parser.add_argument("--cli", action="store_true", help="text mode, no window")
	parser.add_argument("--regenerate", action="store_true",
	                    help="text mode with the last used settings, or the window if the project was never generated")
	parser.add_argument("--yes", action="store_true", help="text mode: don't ask for confirmation")
	parser.add_argument("--clean", action="store_true", help="text mode: delete a build folder generated with other settings")
	parser.add_argument("--no-open", dest="open", action="store_false", help="text mode: don't open the solution")
	parser.add_argument("--pause", action="store_true", help=argparse.SUPPRESS)
	parser.add_argument("--vs", help="Visual Studio year or major version, e.g. 2022 or 17")
	parser.add_argument("--arch", choices=sorted(set(ARCHS) | set(ARCHS.values())), help="x64 or x86 (Win32)")
	parser.add_argument("--build-dir", help="build folder, default <build root>/vs<year>-<arch>")
	parser.add_argument("-D", dest="defines", action="append", default=[], metavar="NAME=VALUE",
	                    help="set an option, e.g. DEM_ASAN=ON or DEM_CPU_ARCH=AVX2")
	parser.add_argument("--no-update-lists", dest="update_lists", action="store_false", default=None,
	                    help="don't update source lists")
	args = parser.parse_args()
	if args.tools:
		args.source = args.source or os.path.join(ENGINE_DIR, "Tools")
		args.title = args.title or "DEM tools"
		args.options, args.options_title = TOOLS_OPTIONS, "Tools options"
	else:
		args.title = args.title or ("DEM engine" if not args.source else os.path.basename(os.path.abspath(args.source)))
		args.source = args.source or ENGINE_DIR
		args.options, args.options_title = ENGINE_OPTIONS, "Engine options"
	args.source = os.path.abspath(args.source)
	args.build_root = os.path.abspath(args.build_root or os.path.join(args.source, "build"))
	args.lists_script = [os.path.abspath(p) for p in args.lists_script]
	return args


def apply_overrides(args, env, settings):
	if args.vs:
		matches = [m for m in VS_GENERATORS if args.vs in (str(m), VS_GENERATORS[m][0])]
		if not matches:
			sys.exit("Unknown Visual Studio version: " + args.vs)
		settings.vs = matches[0]
		if settings.vs not in env.vs_choices:
			env.vs_choices.append(settings.vs)
	if args.arch:
		settings.arch = {v: k for k, v in ARCHS.items()}.get(args.arch, args.arch)
	if args.build_dir:
		settings.build_dir = os.path.abspath(args.build_dir)
	for define in args.defines:
		name, _, value = define.partition("=")
		if name not in args.options:
			sys.exit("Unknown option {}, known: {}".format(name, ", ".join(args.options)))
		spec = args.options[name]
		if normalize(spec, value) is None:
			sys.exit("Invalid value {} for {}, expected {}".format(value, name, "|".join(spec["values"])))
		settings.options[name] = normalize(spec, value)
	if args.update_lists is not None:
		settings.update_lists = args.update_lists


def main():
	args = parse_args()
	env = Environment()
	settings = Settings(env, args.options)
	settings_path = os.path.join(args.build_root, SETTINGS_FILE_NAME)
	settings.load(settings_path, env, args.options)
	apply_overrides(args, env, settings)

	if args.regenerate:
		if os.path.isfile(settings_path):
			args.cli = args.yes = True
		elif sys.stdout and IS_WINDOWS:
			# The window shouldn't keep a console open behind it
			pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
			if os.path.isfile(pythonw):
				subprocess.Popen([pythonw, os.path.abspath(__file__)] + [a for a in sys.argv[1:] if a != "--regenerate"])
				return 0

	if not args.cli:
		try:
			import tkinter as tk
			from tkinter import ttk, filedialog, messagebox
		except ImportError:
			if sys.stdout is None:
				# Under pythonw there is no console for text mode, so open one
				subprocess.Popen([python_for_children(), os.path.abspath(__file__)] + sys.argv[1:] + ["--cli", "--pause"],
				                 creationflags=NEW_CONSOLE)
				return 0
			print("tkinter is not available, using text mode. To get the window install it, e.g.:")
			print("  Debian/Ubuntu: sudo apt install python3-tk    Fedora: sudo dnf install python3-tkinter")
			print("  Windows: rerun the Python installer and enable 'tcl/tk and IDLE'")
		else:
			return run_gui(args, env, settings, settings_path, tk, ttk, filedialog, messagebox)
	code = run_cli(args, env, settings, settings_path)
	if args.pause:
		input("Press Enter to close")
	return code


if __name__ == "__main__":
	try:
		sys.exit(main())
	except SystemExit:
		raise
	except Exception:
		if sys.stderr:
			traceback.print_exc()
		elif IS_WINDOWS:  # pythonw has no console, an error would vanish silently
			import ctypes
			ctypes.windll.user32.MessageBoxW(None, traceback.format_exc(), "Project generator failed", 0x10)
		sys.exit(1)
