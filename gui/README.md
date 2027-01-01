# LOKI Studio

Local GUI over the LOKI command-line programs. It runs a small HTTP server
(Python standard library only) and opens a page in the browser. Nothing leaves
the computer.

```
gui/
+-- loki_studio.pyw         launcher (python or pythonw)
+-- loki_studio.json        default settings (committed)
+-- loki_studio.local.json  your settings (optional, gitignored)
+-- make_shortcut.py        desktop shortcut (Windows) / .desktop entry (Linux)
+-- studio/                 server, program registry, runner, static page
|   +-- projects.py         projects (one workspace directory per project)
|   +-- history.py          CSV archive of finished runs (chart comparison)
|   +-- plots/              static plots drawn in Python (matplotlib) from the CSV files
|   +-- hints/              option lists and help texts for form fields
|       +-- auto/           generated from config/CONFIG_REFERENCE.md (do not edit)
|       +-- common.json     hand-written, overrides auto/
|       +-- <program>.json  hand-written, overrides both
+-- tools/make_hints.py     regenerates hints/auto/ (run after editing CONFIG_REFERENCE.md)
+-- tests/                  python -m unittest discover -s gui/tests
```

## How it works

1. **Home screen**: one tile per LOKI program, grouped by domain.
2. **Program view**:
   - *Input*: browse `<workspace>/INPUT`, pick the data file, preview its first lines.
   - *Settings*: form generated from `config/<program>.json`. Bool = checkbox,
     number = number field, known choices = drop-down, arrays = comma list,
     arrays of objects = JSON text. Changed fields are highlighted.
     *Save as* / *Load* keep named configs in `<workspace>/CONFIG/<program>/`.
   - *Results*: plots (`OUTPUT/IMG`), protocol (`OUTPUT/PROTOCOLS`), CSV
     (`OUTPUT/CSV`), live log, and the exact JSON that was run.
3. **Run** writes the config to `<workspace>/OUTPUT/GUI/runs/<program>_<time>.json`
   and starts the binary with `LOKI_WORKSPACE=<workspace>`. Results are the
   output files modified after the run started.

## Projects

A project keeps the data and the results of one topic together. It is an ordinary
LOKI workspace, so the programs and scripts need no change:

```
<workspace>/                 default workspace, used when no project is open
+-- INPUT/ OUTPUT/ CONFIG/
+-- PROJECTS/
    +-- active_project.json  the project LOKI Studio has open
    +-- Test/
    |   +-- project.json     name, description, date
    |   +-- INPUT/ OUTPUT/ CONFIG/
    +-- Kinematic/
        +-- INPUT/GNSS/gnss_data/   downloaded products (obs, nav, sp3, clk, bias, antex)
        +-- INPUT/GNSS/campaign/    your own RINEX files
        +-- OUTPUT/ CONFIG/
```

- **New project** creates the directories and opens the project. *GNSS folders*
  adds the two `INPUT/GNSS` directories.
- The **Project** list switches between projects. *Default workspace* is the
  workspace from the settings; its files are never moved or deleted.
- **Open INPUT folder** opens the folder in the file manager, to copy data there.
- **GNSS program, own RINEX files**: copy them to `INPUT/GNSS/campaign` and click
  them in the *Input* panel; a second click removes the file. *All OBS files* selects
  every listed file at once. Several files are processed as one session, so pick
  files of one antenna only: type a part of the name (e.g. `212C`) to list just
  those. The beginning shared by all names is shown as `...` and not searched.
  Selected files that overlap in time are reported, as they come from two antennas. NAV files of the receiver are not needed, *Download data* gets them. *Day of the data*
  is filled in from the RINEX header, or choose it in the calendar.
- **Download data** (GNSS program) runs `loki_gnss --download-only` with the
  settings in the form and stores the files in the open project.
- `igs20.atx` (about 60 MB) is not downloaded again when another project or the
  default workspace has it: the project gets a hard link, which takes no disk
  space. Where links are not possible (other disk, FAT) the file is copied.
- To remove a project delete its directory. Files linked into other projects stay.
- Command line: `./scripts/loki.sh run gnss release --workspace <workspace>/PROJECTS/Kinematic`.

## Python plots

After a run Studio draws static plots from the CSV files with matplotlib and shows
them first in the *Plots* tab. Files go to `OUTPUT/IMG` in
the format set by `plots.output_format`:

| Program | Plots |
|---|---|
| Homogeneity | `overview`, `segments`, `season`, `outliers`, `diagnostics` |
| Outlier | `overview`, `detail`, `counts`, `season`, `diagnostics`, `hat_matrix` (that method only) |
| Filter | `overview`, `diagnostics` |
| Regression | `overview`, `prediction`, `influence`, `diagnostics` |
| Decomposition | `components`, `diagnostics` |
| Stationarity | `overview`, `correlogram`, `diagnostics` |
| ARIMA | `overview`, `forecast`, `correlogram`, `diagnostics` |
| SSA | `overview`, `components`, `variance`, `wcorr`, `diagnostics` |
| Spectral | `spectrum`, `spectrogram` |
| Kalman | `overview`, `forecast`, `innovations`, `diagnostics` |
| QC | `overview`, `coverage` (two days or longer), `distribution` |
| Clustering | `overview`, `features`, `silhouette` |
| Simulate | `envelope`, `replicas`, `statistics`, `parameters` |
| EVT | `pot_threshold`, `pot_fit`, `pot_return_levels`, `block_maxima_fit`, `block_maxima_return_levels` |
| Kriging | `predictions`, `variogram`, `crossval` |
| Spline | `overview`, `crossval`, `diagnostics` |
| Spatial | `map`, `uncertainty`, `variogram`, `crossval` |
| Multivariate | `channels`, `correlation`, and for each enabled method `ccf`, `pca`, `pca_scores`, `mssa`, `var`, `var_residuals`, `factor`, `factor_scores`, `cca`, `lda`, `mahalanobis`, `manova` |
| Transform | `points`, `accuracy`, `frame_shift` between two reference frames, `distortion` of a map projection, and for each simulated point `covariance_[n]` |
| Geodetic problems | `distances` |
| Satellite orbits | `ground_track`, `elements`, `forces`; `pass_times`, `sky_tracks`; `fit_models`, `fit_residuals` |
| Time and sky | `daylight`, `day_length`, `sun_paths`; `sun_position`; `ut1`; `target`; `position`, `sights` |
| GNSS | `satcount`, `skyplot`, `elevation`, `spp_...` / `ppp_...`: `solution`, `position`, `scatter`, `residuals`; `spp_isb`, `ppp_satellites`; `trajectory`, `motion` (kinematic) |
| GNSS quality control | `satellites`, `tracking_[system]`, `signals`, `signals_elevation`, `sky` |

No program uses gnuplot in Studio: the plot flags in `plots` and `gnss.figures` have no
effect there and the config stored with the run has them all off. Started from the
command line, or in Studio without matplotlib, the programs draw with gnuplot as before.
The programs must be built from the same version as Studio, older ones do not write all
the tables the plots need.

matplotlib is optional. Without it everything else works and the log says that the
Python plots were skipped. Install it for the Python that starts Studio:

```
python -m pip install -r gui/requirements-plots.txt
pacman -S mingw-w64-ucrt-x86_64-python-matplotlib     # only if that Python is from MSYS2
```

The same plots from the command line, e.g. PDF for an article (run in `gui/`):

```
python -m studio.plots homogeneity <workspace>/OUTPUT/CSV/homogeneity_X_col_3.csv --out <dir> --format pdf
```

To add a program: write `gui/studio/plots/<program>.py` with `figures(csv_path)`
and add it to `PLOTTERS` in `plots/names.py`, and to `_plotter()` and
`GNUPLOT_REPLACED` in `plots/__init__.py`. `style.py` has the look, `series.py` and
`field.py` the figures shared by several programs, `table.py` reads tables written by
`loki::io::CsvTable` (columns of different length).

## Chart tab

Interactive chart of the CSV files a run wrote, drawn in the browser without any
extra library (works offline).

- **Run / File**: which run and which CSV file. Every finished run keeps a copy of
  its CSV files in `OUTPUT/GUI/runs/<program>_<date>_<time>/` (the last 20 runs per
  program), because the next run overwrites `OUTPUT/CSV`.
  *OUTPUT/CSV (files now on disk)* shows files from command-line runs too.
- **X / Y**: columns to plot (up to 8 Y columns). An `mjd` column is shown as a
  calendar date (UTC).
- **Compare with**: the same file from another run, drawn dashed in the same colours.
- Drag a box to zoom (a flat box zooms only X), mouse wheel zooms X, double click
  resets. Hover shows the values, a click on a legend item hides the series.
  **PNG** saves the chart as an image.

## Field help and options

Hover a field name to see its description. Drop-downs list the values documented
in `CONFIG_REFERENCE.md`; a value is offered only if the same string exists in the
C++ sources. *other value...* accepts any string the program may know.

After editing `CONFIG_REFERENCE.md` run `python gui/tools/make_hints.py`.
It rewrites `hints/auto/` and reports documented values unknown to the code and
config defaults that are not documented options. A unit test fails when
`hints/auto/` is out of date.

## Settings

Create `gui/loki_studio.local.json` with the keys you need:

```json
{
    "build_dir": "build/release",
    "workspace": "C:/Users/<name>/Documents/LOKI_WS",
    "extra_path": ["C:/msys64/ucrt64/bin", "C:/Program Files/gnuplot/bin"]
}
```

| Key | Default | Meaning |
|---|---|---|
| `loki_root` | parent of `gui/` | Repository root (contains `config/`). |
| `build_dir` | first of `build/release`, `build/debug`, ... with `apps/` | Where the compiled programs are. Relative to `loki_root`. |
| `workspace` | `LOKI_WORKSPACE`, else `workspace` of `config/outlier.json` resolved against `loki_root` | Data root with `INPUT/` and `OUTPUT/`. |
| `projects_dir` | `PROJECTS` | Directory with the projects. Relative to `workspace`. |
| `extra_path` | `[]` | Directories put in front of `PATH` for the programs (MinGW runtime DLLs, gnuplot). Relative to `loki_root`. |
| `samples_dir` | `""` | Package only: its `INPUT/` is copied into the workspace when the workspace is first created. |
| `server.port` | `8780` | First port tried; the next free one is used if it is taken. |

The *Paths* button on the home screen shows the values in use.

## Start

```
python gui/loki_studio.pyw          # with console (server log)
python gui/make_shortcut.py         # desktop shortcut, then double-click it
```

Requires Python 3.8+. No extra packages, except matplotlib for the optional *Python plots*.

- **Quit** (top right) stops the server. Starting LOKI Studio again also stops an
  older instance still running on the same port, so the browser never shows a stale one.
- Settings and binaries are re-checked each time the home screen loads: after a
  new build press F5, no restart needed.

## Package for colleagues (Windows)

One zip that runs on a PC without Python, MSYS2 and gnuplot:

```
python tools/package/make_package.py       # Python from python.org, not the MSYS2 one
python tools/package/test_package.py build/package/LOKI_Studio_<version>_win64.zip --gnss
```

The first command builds the programs, compiles CRX2RNX, downloads gnuplot, packs
Studio with PyInstaller and writes `build/package/LOKI_Studio_<version>_win64.zip`.
The second one runs every program from the zip with only the Windows folders in
`PATH`. `--mingw-bin` sets another MSYS2 folder, `--no-gnuplot` leaves gnuplot out.

```
LOKI_Studio/
+-- LOKI Studio.exe, _internal/   Studio with Python inside
+-- loki_studio.json              settings (workspace = ~/LOKI_WS)
+-- programs/                     the LOKI programs, programs/dll = their libraries
+-- gnuplot/, tools/hatanaka/     third-party programs
+-- config/, samples/             configs that work on the sample data
+-- licenses/THIRD_PARTY.txt      what is inside and under which licence
+-- README.txt                    instructions for the colleague
```

The GitHub workflow *Package* does the same. It keeps the zip only when it is
started by hand with *upload* ticked.
