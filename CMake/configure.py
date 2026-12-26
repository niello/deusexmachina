#!/usr/bin/env python3
#
# Generates an IDE project for the DEM engine, its tools or a game based on it, with options picked in a window.
# Needs only Python 3.8+ with its standard library. Works in text mode with --cli or when tkinter is missing.
#
#   configure.py                                         engine project
#   configure.py --tools                                 tools project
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
ENGINE_LISTS_SCRIPT = os.path.join(ENGINE_DIR, "CMake", "update_source_lists.py")  # for both the engine and the tools
IS_WINDOWS = os.name == "nt"
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)  # child processes must not flash consoles under pythonw
SETTINGS_FILE_NAME = "configure-last.json"
WINDOW_FILE_NAME = "configure-window.json"
ARCHS = ("x64", "x86")
ON_OFF = ("ON", "OFF")

# Values are passed to CMake as is, and defaults must match the ones in CMake code. An option without "values" is a path.
ENGINE_OPTIONS = {
	"DEM_CPU_ARCH": {
		"label": "CPU instruction set",
		"values": ("SSE2", "AVX", "AVX2"),
		"default": "SSE2",
		"tip": "Newer instruction sets make math faster, but on a CPU without them\n"
		       "the game crashes at startup without any message.\n"
		       "SSE2 runs on any x64 CPU.\n"
		       "AVX needs Intel Sandy Bridge or AMD Bulldozer (2011) or newer.\n"
		       "AVX2 needs Intel Haswell (2013) or AMD Excavator (2015) or newer, like nearly all current gaming PCs.",
	},
	"DEM_CPU_PCLMULQDQ": {
		"label": "Use PCLMULQDQ",
		"values": ON_OFF,
		"default": "OFF",
		"tip": "Changes HRD loading only on CPUs without AVX2. It becomes slightly faster on most of them, but slower\n"
		       "on those without this instruction, mostly from before 2011. The game still runs on any of them.",
	},
	"DEM_RENDER_DEBUG": {
		"label": "Render API debugging",
		"values": ON_OFF,
		"default": "ON",
		"column": 1,
		"tip": "Turns on D3D11 validation messages, object names and GPU event markers\n"
		       "for debugging with RenderDoc or PIX. Makes rendering slower.",
	},
	"DEM_ASAN": {
		"label": "Address sanitizer (ASan)",
		"values": ON_OFF,
		"default": "OFF",
		"column": 1,
		"tip": "Catches memory errors at runtime by building everything with /fsanitize=address.\n"
		       "Makes the game much slower.",
	},
}
TOOLS_OPTIONS = {
	"FBX_SDK_PATH": {
		"label": "FBX SDK folder",
		"default": "",
		"tip": "When empty, the newest FBX SDK in Program Files\\Autodesk is used.\n"
		       "x86 builds skip versions 2020.3.4 and newer, which have no 32-bit libraries.",
	},
}


def normalize(spec, value):
	"""Returns the value as passed to CMake, or None if the option doesn't accept it."""
	if "values" not in spec:
		return str(value).strip()
	value = str(value).strip().upper()
	return value if value in spec["values"] else None


def load_json(path):
	try:
		with open(path, encoding="utf-8") as f:
			return json.load(f)
	except (OSError, ValueError):
		return None


def save_json(path, data):
	try:
		os.makedirs(os.path.dirname(path), exist_ok=True)
		with open(path, "w", encoding="utf-8") as f:
			json.dump(data, f, indent="\t")
	except OSError:
		pass


def run_json(cmd):
	try:
		return json.loads(subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW,
		                                 check=True).stdout)
	except (OSError, ValueError, subprocess.CalledProcessError):
		return None


# Another IDE or build tool needs a class with the same members as VisualStudio, added to Environment.
class VisualStudio:
	ide = "Visual Studio"
	YEARS = {18: "2026", 17: "2022", 16: "2019"}
	CXX20_MIN_VERSIONS = {16: (16, 11)}
	PLATFORMS = {"x64": "x64", "x86": "Win32"}

	def __init__(self, major, version=None, name=None, bundled_cmake=None):
		year = self.YEARS[major]
		self.key = "vs" + year
		self.cmake_generator = "Visual Studio {} {}".format(major, year)
		self.installed = version is not None
		self.version = version or (major,)
		min_version = self.CXX20_MIN_VERSIONS.get(major)
		missing = " ({} or newer not detected)".format(".".join(map(str, min_version))) if min_version else " (not detected)"
		self.label = name or "Visual Studio {}{}".format(year, "" if version else missing)
		self.bundled_cmake = bundled_cmake

	@classmethod
	def detect(cls):
		"""Returns all supported versions, newest first. An installed one uses its newest instance with the C++ toolset."""
		program_files = os.environ.get("ProgramFiles(x86)") or os.environ.get("ProgramFiles") or ""
		vswhere = os.path.join(program_files, "Microsoft Visual Studio", "Installer", "vswhere.exe")
		found = {}
		for inst in run_json([vswhere, "-all", "-prerelease", "-products", "*", "-format", "json", "-utf8",
		                      "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"]) or []:
			version = tuple(int(p) for p in inst.get("installationVersion", "").split(".") if p.isdigit())
			if (version and version[0] in cls.YEARS and version >= cls.CXX20_MIN_VERSIONS.get(version[0], ())
			    and (version[0] not in found or version > found[version[0]].version)):
				cmake = os.path.join(inst.get("installationPath", ""), "Common7", "IDE", "CommonExtensions", "Microsoft",
				                     "CMake", "CMake", "bin", "cmake.exe")
				found[version[0]] = cls(version[0], version, inst.get("displayName"), cmake)
		return [found.get(major) or cls(major) for major in sorted(cls.YEARS, reverse=True)]

	def platform(self, arch):
		return self.PLATFORMS[arch]

	def option_supported(self, spec):
		return self.version >= spec.get("min_vs", ())

	def find_project(self, build_dir):
		found = glob.glob(os.path.join(build_dir, "*.sln*"))
		return found[0] if found else None

	def activate(self, project):
		"""Brings to front the Visual Studio that has this project open. Returns False if there is none.
		Each instance registers its automation object in the COM Running Object Table as !VisualStudio.DTE.<version>:<pid>."""
		import ctypes
		from ctypes import byref, c_void_p, c_wchar_p

		class Variant(ctypes.Structure):
			_fields_ = [("type", ctypes.c_ushort), ("reserved", ctypes.c_ushort * 3), ("value", c_void_p), ("extra", c_void_p)]

		def call(obj, index, *args):
			method = ctypes.cast(obj, ctypes.POINTER(ctypes.POINTER(c_void_p))).contents[index]
			result = ctypes.WINFUNCTYPE(ctypes.c_long, *[c_void_p] * (len(args) + 1))(method)(obj, *args)
			if result < 0:
				raise OSError(result)
			return result

		def invoke(obj, name, flags=2):  # 2 gets a property, 1 calls a method
			iid_null, dispid, result = (ctypes.c_byte * 16)(), ctypes.c_long(), Variant()
			call(obj, 5, byref(iid_null), byref(c_wchar_p(name)), 1, 0, byref(dispid))  # IDispatch::GetIDsOfNames
			call(obj, 6, dispid.value, byref(iid_null), 0, flags, byref((c_void_p * 3)()), byref(result), None, None)  # Invoke
			return result.value

		iid_dispatch = (ctypes.c_byte * 16).from_buffer_copy(bytes.fromhex("0004020000000000c000000000000046"))
		ole32 = ctypes.oledll.ole32
		ole32.CoInitialize(None)
		try:
			rot, context, monikers, moniker = c_void_p(), c_void_p(), c_void_p(), c_void_p()
			ole32.GetRunningObjectTable(0, byref(rot))
			ole32.CreateBindCtx(0, byref(context))
			call(rot, 9, byref(monikers))  # EnumRunning
			while call(monikers, 3, 1, byref(moniker), None) == 0:  # Next
				name = c_wchar_p()
				call(moniker, 20, context, None, byref(name))  # GetDisplayName
				if not name.value.startswith("!VisualStudio.DTE."):
					continue
				try:
					unknown, dte = c_void_p(), c_void_p()
					call(rot, 6, moniker, byref(unknown))  # GetObject
					call(unknown, 0, byref(iid_dispatch), byref(dte))  # QueryInterface
					path = invoke(invoke(dte, "Solution"), "FullName")
					if path and os.path.normcase(ctypes.wstring_at(path)) == os.path.normcase(project):
						ctypes.windll.user32.AllowSetForegroundWindow(int(name.value.rpartition(":")[2]))
						invoke(invoke(dte, "MainWindow"), "Activate", 1)
						return True
				except OSError:
					pass  # a busy or closing instance
			return False
		except OSError:
			return False
		finally:
			ole32.CoUninitialize()  # also releases the objects received from Visual Studio

	def open(self, project):
		os.startfile(project)


class Environment:
	def __init__(self):
		self.all_generators = VisualStudio.detect()
		self.cmakes = []  # (path, version, generator names), with CMake from PATH before the ones bundled with IDEs
		for path in filter(None, [shutil.which("cmake")] + [g.bundled_cmake for g in self.all_generators]):
			caps = run_json([path, "-E", "capabilities"])
			if caps:
				self.cmakes.append((path, caps["version"]["string"], {g["name"] for g in caps.get("generators", [])}))

		# Prefer installed generators that some CMake supports, but always list something to preselect
		known = [g for g in self.all_generators if self.find_cmake(g)]
		self.generators = [g for g in known if g.installed] or known or self.all_generators

	def find_cmake(self, gen):
		return next(((path, version) for path, version, names in self.cmakes if gen.cmake_generator in names), None)

	def generator(self, key):
		return next((g for g in self.all_generators if g.key == key), None)


class Settings:
	def __init__(self, env, options):
		self.generator = env.generators[0].key
		self.arch = ARCHS[0]
		self.build_dir = ""  # empty means it's named after the generator and architecture
		self.options = {name: spec["default"] for name, spec in options.items()}
		self.update_lists = True
		self.open_after = True

	def load(self, path, env, options):
		data = load_json(path)
		if not isinstance(data, dict):
			return
		if data.get("generator") in [g.key for g in env.generators]:
			self.generator = data["generator"]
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
		save_json(path, self.__dict__)


def default_build_dir(build_root, gen, arch):
	return os.path.join(build_root, "{}-{}".format(gen.key, arch))


def cache_conflict(build_dir, source_dir, gen, arch):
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
	if cache.get("CMAKE_GENERATOR") != gen.cmake_generator:
		reasons.append(cache.get("CMAKE_GENERATOR") or "another generator")
	if cache.get("CMAKE_GENERATOR_PLATFORM") != gen.platform(arch):
		reasons.append("platform " + (cache.get("CMAKE_GENERATOR_PLATFORM") or "default"))
	home = cache.get("CMAKE_HOME_DIRECTORY")
	if home and os.path.normcase(os.path.abspath(home)) != os.path.normcase(source_dir):
		reasons.append("source " + home)
	return ", ".join(reasons) or None


def python_for_children():
	"""Returns console Python even under pythonw, because child processes need a working stdout."""
	exe = sys.executable
	console = os.path.join(os.path.dirname(exe), "python.exe")
	return console if os.path.basename(exe).lower() == "pythonw.exe" and os.path.isfile(console) else exe


def build_steps(args, env, gen, settings, build_dir):
	steps = []
	if settings.update_lists:
		for script in [ENGINE_LISTS_SCRIPT] + args.lists_script:
			steps.append(("Updating source lists with " + script, [python_for_children(), "-u", script]))
	cmake = env.find_cmake(gen)
	cmd = [cmake[0] if cmake else "cmake", "-G", gen.cmake_generator, "-A", gen.platform(settings.arch),
	       "-S", args.source, "-B", build_dir]
	for name, spec in args.options.items():
		cmd += ["-D", name + "=" + (settings.options[name] if gen.option_supported(spec) else spec["default"])]
	steps.append(("Generating {} {}".format(gen.cmake_generator, settings.arch), cmd))
	return steps


def run_steps(steps, emit):
	env = dict(os.environ, PYTHONUNBUFFERED="1", PYTHONIOENCODING="utf-8")
	for description, cmd in steps:
		emit("> " + description)
		emit("  " + subprocess.list2cmdline(cmd))
		try:
			proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, creationflags=NO_WINDOW)
		except OSError as e:
			emit("Couldn't start it. {}".format(e))
			return False
		for raw in iter(proc.stdout.readline, b""):
			emit(raw.decode("utf-8", "replace").rstrip("\r\n"))
		if proc.wait() != 0:
			emit("Failed with exit code {}".format(proc.returncode))
			return False
	return True


def open_project(gen, build_dir, emit):
	project = gen.find_project(build_dir)
	if not project:
		return
	if gen.activate(project):
		emit("{} is already open in {}".format(project, gen.ide))
	else:
		gen.open(project)


def run_cli(args, env, settings, settings_path):
	sys.stdout.reconfigure(errors="replace")
	gen = env.generator(settings.generator)
	build_dir = settings.build_dir or default_build_dir(args.build_root, gen, settings.arch)
	cmake = env.find_cmake(gen)
	rows = [("Generator", gen.label), ("Architecture", settings.arch), ("Build folder", build_dir)]
	for name, spec in args.options.items():
		rows.append((spec["label"], (settings.options[name] or "auto") if gen.option_supported(spec) else "unsupported"))
	rows.append(("CMake", cmake[0] if cmake else "not found"))
	width = max(len(label) for label, _ in rows) + 2
	print(args.title)
	for label, value in rows:
		print("  " + (label + ":").ljust(width) + value)
	print("Use --generator, --arch, --build-dir or -D NAME=VALUE to change them.")

	interactive = sys.stdin is not None and sys.stdin.isatty() and not args.yes
	if interactive and input("Generate? [Y/n] ").strip().lower() not in ("", "y", "yes"):
		return 1

	conflict = cache_conflict(build_dir, args.source, gen, settings.arch)
	if conflict:
		print("The build folder can't be reused, because it was generated for {}.".format(conflict))
		if not (args.clean or (interactive and input("Delete it and continue? [y/N] ").strip().lower() in ("y", "yes"))):
			print("Delete it with --clean or choose another folder with --build-dir.")
			return 1
		shutil.rmtree(build_dir)

	ok = run_steps(build_steps(args, env, gen, settings, build_dir), print)
	print("Done" if ok else "FAILED")
	if ok:
		settings.save(settings_path)
		if settings.open_after and args.open:
			open_project(gen, build_dir, print)
	return 0 if ok else 1


def run_gui(args, env, settings, settings_path):
	import tkinter as tk
	from tkinter import ttk, filedialog, messagebox

	if IS_WINDOWS:
		import ctypes.wintypes
		user32 = ctypes.windll.user32
		try:
			ctypes.windll.shcore.SetProcessDpiAwareness(1)  # crisp text on scaled displays
		except OSError:
			pass

	class Tooltip:
		def __init__(self, widget, text):
			self.widget, self.text, self.window = widget, text, None
			widget.bind("<Enter>", self.show, add="+")
			widget.bind("<Leave>", self.hide, add="+")

		def show(self, _event=None):
			if self.window:
				return
			self.window = tk.Toplevel(self.widget)
			self.window.wm_overrideredirect(True)
			self.window.wm_geometry("+{}+{}".format(self.widget.winfo_rootx() + 16,
			                                        self.widget.winfo_rooty() + self.widget.winfo_height() + 4))
			tk.Label(self.window, text=self.text, justify="left", background="#ffffe0", relief="solid",
			         borderwidth=1, padx=6, pady=4).pack()

		def hide(self, _event=None):
			if self.window:
				self.window.destroy()
				self.window = None

	root = tk.Tk()
	root.title(args.title + " - generate project")
	root.minsize(560, 480)
	root.withdraw()  # shown when its content is built and its position is known
	pad ={"padx": 8, "pady": 4}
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

	gen_labels = [g.label for g in env.generators]
	gen_var = tk.StringVar(value=env.generator(settings.generator).label)
	ttk.Label(frame, text="Generator:").grid(row=0, column=0, sticky="w", **pad)
	gen_combo = ttk.Combobox(frame, textvariable=gen_var, values=gen_labels, state="readonly")
	gen_combo.grid(row=0, column=1, columnspan=2, sticky="ew", **pad)
	Tooltip(gen_combo, "IDE or build tool to generate the project for, from the ones installed here.\n"
	                   "Only Visual Studio with the C++ toolset is supported for now.")

	arch_var = tk.StringVar(value=settings.arch)
	ttk.Label(frame, text="Architecture:").grid(row=1, column=0, sticky="w", **pad)
	arch_frame = ttk.Frame(frame)
	arch_frame.grid(row=1, column=1, columnspan=2, sticky="w", **pad)
	for arch in ARCHS:
		ttk.Radiobutton(arch_frame, text=arch, value=arch, variable=arch_var).pack(side="left", padx=(0, 12))

	build_var = tk.StringVar(value=settings.build_dir or default_build_dir(
		args.build_root, env.generator(settings.generator), settings.arch))
	ttk.Label(frame, text="Build folder:").grid(row=2, column=0, sticky="w", **pad)
	build_entry = ttk.Entry(frame, textvariable=build_var)
	build_entry.grid(row=2, column=1, sticky="ew", **pad)
	Tooltip(build_entry, "Named after the generator and architecture unless you change it,\n"
	                     "so switching between them never breaks an existing build.")

	opt_frame = ttk.LabelFrame(root, text=args.options_title)
	opt_frame.pack(fill="x", padx=10, pady=4)
	columns, option_vars, option_widgets = {}, {}, {}
	for name, spec in args.options.items():
		column = spec.get("column", 0)
		if column not in columns:
			columns[column] = ttk.Frame(opt_frame)
			columns[column].grid(row=0, column=column, sticky="new")
			columns[column].columnconfigure(1, weight=1)
			opt_frame.columnconfigure(column, weight=1)
		parent = columns[column]
		row = parent.grid_size()[1]
		var = tk.StringVar(value=settings.options[name])
		values = spec.get("values")
		if values == ON_OFF:
			widget = ttk.Checkbutton(parent, text=spec["label"], variable=var, onvalue="ON", offvalue="OFF")
			widget.grid(row=row, column=0, columnspan=3, sticky="w", **pad)
		else:
			ttk.Label(parent, text=spec["label"] + ":").grid(row=row, column=0, sticky="w", **pad)
			if values:
				widget = ttk.Combobox(parent, textvariable=var, values=values, state="readonly", width=8)
				widget.grid(row=row, column=1, sticky="w", **pad)
			else:
				widget = ttk.Entry(parent, textvariable=var)
				widget.grid(row=row, column=1, sticky="ew", **pad)
				add_browse_button(parent, row, var)
		Tooltip(widget, spec["tip"])
		option_vars[name], option_widgets[name] = var, widget

	act_frame = ttk.Frame(root)
	act_frame.pack(fill="x", padx=10, pady=4)
	update_var = tk.BooleanVar(value=settings.update_lists)
	update_check = ttk.Checkbutton(act_frame, text="Update source lists", variable=update_var)
	update_check.pack(side="left")
	Tooltip(update_check, "Rescans source folders and rewrites the src.cmake lists before generating.\n"
	                      "Needed after adding, removing or renaming source files.")
	open_var = tk.BooleanVar(value=settings.open_after)
	open_check = ttk.Checkbutton(act_frame, variable=open_var)
	open_check.pack(side="left", padx=12)

	btn_frame = ttk.Frame(root)
	btn_frame.pack(fill="x", padx=10, pady=4)
	generate_btn = ttk.Button(btn_frame, text="Generate", default="active")
	generate_btn.pack(side="left")
	open_btn = ttk.Button(btn_frame)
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

	def selected_generator():
		return env.generators[gen_labels.index(gen_var.get())]

	def current_build_dir():
		return os.path.abspath(build_var.get().strip() or default_build_dir(args.build_root, selected_generator(), arch_var.get()))

	no_cmake = "No CMake found that supports this generator. Install CMake and add it to PATH."

	def refresh(*_):
		gen = selected_generator()
		if state["build_dir_auto"]:
			build_var.set(default_build_dir(args.build_root, gen, arch_var.get()))
		idle = not state["running"]
		for name, spec in args.options.items():
			option_widgets[name].state(["!disabled"] if idle and gen.option_supported(spec) else ["disabled"])
		open_btn.configure(text="Open in " + gen.ide)
		open_check.configure(text="Open in {} when done".format(gen.ide))
		open_btn.state(["!disabled"] if idle and gen.find_project(current_build_dir()) else ["disabled"])
		generate_btn.state(["!disabled"] if idle else ["disabled"])
		if idle and not env.find_cmake(gen):
			set_status(no_cmake, "red")
		elif idle and status_var.get() == no_cmake:
			set_status("")

	def on_build_dir_edit(*_):
		state["build_dir_auto"] = False
		refresh()

	def generate():
		if state["running"]:
			return
		gen = selected_generator()
		settings.generator = gen.key
		settings.arch = arch_var.get()
		settings.build_dir = "" if state["build_dir_auto"] else build_var.get().strip()
		settings.options = {name: normalize(args.options[name], var.get()) for name, var in option_vars.items()}
		settings.update_lists = update_var.get()
		settings.open_after = open_var.get()
		build_dir = current_build_dir()
		conflict = cache_conflict(build_dir, args.source, gen, settings.arch)
		if conflict:
			if not messagebox.askyesno("Delete build folder?", "The folder\n{}\nwas generated for {}.\n\n"
			                           "Delete it and generate again?".format(build_dir, conflict), icon="warning"):
				return
			try:
				shutil.rmtree(build_dir)
			except OSError as e:
				messagebox.showerror("Can't delete folder", "{}\n\nClose {} if it has this project open.".format(e, gen.ide))
				return

		steps = build_steps(args, env, gen, settings, build_dir)

		def worker():
			try:
				ok = run_steps(steps, events.put)
			except Exception:
				events.put(traceback.format_exc())
				ok = False
			events.put(lambda: finish(ok))

		def finish(ok):
			state["running"] = False
			set_status("Done" if ok else "Failed, see the output", "green" if ok else "red")
			if ok:
				settings.save(settings_path)
				if settings.open_after:
					open_in_background(gen, build_dir)
			refresh()

		state["running"] = True
		set_status("Working...")
		log.configure(state="normal")
		log.delete("1.0", "end")
		log.configure(state="disabled")
		refresh()
		threading.Thread(target=worker, daemon=True).start()

	# Tk widgets must only be touched from this thread, so other threads send log lines and callbacks through a queue
	events = queue.Queue()

	def poll():
		try:
			while True:
				item = events.get_nowait()
				item() if callable(item) else log_line(item)
		except queue.Empty:
			root.after(30, poll)

	def open_in_background(gen, build_dir):
		# Waiting for a busy Visual Studio must not freeze the window
		def run():
			try:
				open_project(gen, build_dir, events.put)
			except Exception:
				events.put(traceback.format_exc())
		threading.Thread(target=run).start()

	add_browse_button(frame, 2, build_var, on_build_dir_edit)
	generate_btn.configure(command=generate)
	open_btn.configure(command=lambda: open_in_background(selected_generator(), current_build_dir()))
	gen_combo.bind("<<ComboboxSelected>>", refresh)
	arch_var.trace_add("write", refresh)
	build_entry.bind("<KeyRelease>", on_build_dir_edit)
	root.bind("<Return>", lambda _e: generate())

	refresh()
	cmake = env.find_cmake(selected_generator())
	if cmake:
		log_line("CMake {1} at {0}".format(*cmake))
	# Kept apart from the settings, because those are saved only by a successful generation
	geometry_path = os.path.join(args.build_root, WINDOW_FILE_NAME)
	root.update_idletasks()
	width, height, x, y = max(root.winfo_reqwidth(), 560), max(root.winfo_reqheight(), 480), None, None
	try:
		size, _, position = load_json(geometry_path).partition("+")
		width, height = map(int, size.split("x"))
		x, y = map(int, position.split("+"))
		# Monitors may have changed since the last run, and a window outside all of them can't be reached
		if IS_WINDOWS and not user32.MonitorFromPoint(ctypes.wintypes.POINT(x + 40, y + 10), 0):
			x = y = None
	except (AttributeError, ValueError):  # no file yet, or a broken one
		pass
	if x is None:
		x, y = (root.winfo_screenwidth() - width) // 2, (root.winfo_screenheight() - height) // 2
	root.geometry("{}x{}+{}+{}".format(width, height, x, y))
	if IS_WINDOWS:
		# Maximizing makes no sense here. Without this style, neither the button nor double-clicking the title maximizes.
		hwnd = user32.GetParent(root.winfo_id())
		user32.SetWindowLongW(hwnd, -16, user32.GetWindowLongW(hwnd, -16) & ~0x10000)  # GWL_STYLE without WS_MAXIMIZEBOX
	# When started from a console with "start", the window may appear minimized or behind the console
	root.after(50, lambda: (root.deiconify(), root.lift(), root.focus_force()))
	poll()

	def close():
		if root.state() == "normal":
			save_json(geometry_path, root.geometry())
		root.destroy()

	root.protocol("WM_DELETE_WINDOW", close)
	root.mainloop()
	return 0


def parse_args():
	parser = argparse.ArgumentParser(description="Generate an IDE project for DEM, its tools or a game.")
	parser.add_argument("--tools", action="store_true", help="generate the tools project")
	parser.add_argument("--source", help="folder with the top-level CMakeLists.txt, the engine by default")
	parser.add_argument("--build-root", help="where build folders go, <source>/build by default")
	parser.add_argument("--lists-script", action="append", default=[],
	                    help="script that updates the project's own source lists after the engine's ones, can be repeated")
	parser.add_argument("--title", help="project name for the window title")
	parser.add_argument("--cli", action="store_true", help="work in text mode without a window")
	parser.add_argument("--regenerate", action="store_true",
	                    help="regenerate in text mode with the last used settings, or open the window if there are none")
	parser.add_argument("--yes", action="store_true", help="don't ask for confirmation in text mode")
	parser.add_argument("--clean", action="store_true",
	                    help="delete a build folder generated with other settings without asking in text mode")
	parser.add_argument("--no-open", dest="open", action="store_false", help="don't open the project in the IDE in text mode")
	parser.add_argument("--pause", action="store_true", help=argparse.SUPPRESS)
	parser.add_argument("--generator", help="IDE or build tool, e.g. vs2026 or vs2022")
	parser.add_argument("--arch", choices=ARCHS)
	parser.add_argument("--build-dir", help="build folder, <build root>/<generator>-<arch> by default")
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
	if args.generator:
		gen = env.generator(args.generator.lower())
		if not gen:
			sys.exit("Unknown generator {}. Use one of {}.".format(args.generator, ", ".join(g.key for g in env.all_generators)))
		settings.generator = gen.key
		if gen not in env.generators:
			env.generators.append(gen)
	if args.arch:
		settings.arch = args.arch
	if args.build_dir:
		settings.build_dir = os.path.abspath(args.build_dir)
	for define in args.defines:
		name, _, value = define.partition("=")
		if name not in args.options:
			sys.exit("Unknown option {}. Use one of {}.".format(name, ", ".join(args.options)))
		value = normalize(args.options[name], value)
		if value is None:
			sys.exit("Invalid value for {}. Use one of {}.".format(name, ", ".join(args.options[name]["values"])))
		settings.options[name] = value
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
			import tkinter
		except ImportError:
			if sys.stdout is None:
				# Under pythonw there is no console for text mode, so open one
				subprocess.Popen([python_for_children(), os.path.abspath(__file__)] + sys.argv[1:] + ["--cli", "--pause"],
				                 creationflags=subprocess.CREATE_NEW_CONSOLE)
				return 0
			print("tkinter is missing, so this runs in text mode. To get the window, install tkinter.")
			print("On Windows, run the Python installer again and select 'tcl/tk and IDLE'.")
			print("On Debian or Ubuntu, run sudo apt install python3-tk. On Fedora, run sudo dnf install python3-tkinter.")
		else:
			return run_gui(args, env, settings, settings_path)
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
		elif IS_WINDOWS:  # pythonw has no console, so the error would vanish
			import ctypes
			ctypes.windll.user32.MessageBoxW(None, traceback.format_exc(), "Project generator failed", 0x10)
		sys.exit(1)
