# Multiple-Layer Pattern Matching

This repository contains a C++17 GDS pattern-matching engine for IC layouts. It searches for pattern geometries inside target layouts using GHT-style corner voting, optional true-corner filtering, optional exact geometric verification, and optional edge-move variants.

## Repository Layout

- `src/`: matcher implementation.
- `3rd_party/gdstk/`: vendored GDSII reader/writer sources used by the build.
- `case/`: runnable YAML configs and GDS inputs.
- `case/scalability/`: generated scalability layouts and configs, when present.
- `tools/`: conversion helpers for generated cases.
- `docs/`: paper tables, figures, and design notes.

## Dependencies

Install a C++17 compiler and CMake 3.16 or newer. The build also needs these system packages:

- `yaml-cpp`
- `qhull_r`
- `absl`
- `OpenMP`
- `zlib`
- `libm`

On Ubuntu-like systems, the package names are typically:

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake libyaml-cpp-dev libqhull-dev libabsl-dev zlib1g-dev
```

## Download  test GDS files and config yamls from:
    https://huggingface.co/datasets/kiv12701/ght-mlpm-layouts/

## Build

Configure and build from the repository root:

```bash
cmake -S . -B build
cmake --build build -j
```

The executable is written to `build/pattern_matching`.

## Run

The checked-in YAML files use paths such as `../case/...`, so run the executable from the `build/` directory:

```bash
cd build
./pattern_matching ../case/7nm-asps/config_1.yaml
```

More examples:

```bash
cd build
./pattern_matching ../case/single-layer/one_config/config_01.yaml
./pattern_matching ../case/eda_2023/two_config/public_small_lib1.yaml
./pattern_matching ../case/eda_2024/config/public_small_pattern1.yaml
```

The default runtime thread count is 1. Override it with `MLPM_THREADS`:

```bash
cd build
MLPM_THREADS=8 ./pattern_matching ../case/7nm-asps/config_1.yaml
```

## Output

The program currently writes match markers to `example.gds` in the current working directory. If you run from `build/`, the output file is `build/example.gds`.

The YAML `output_path` field is still parsed for compatibility with the existing configs, but the current writer does not use it.

## YAML Fields

Each config provides:

- `pattern_path`, `layout_path`: GDS input paths, relative to the process working directory.
- `pattern_marker`: marker layer/datatype used to determine the pattern box.
- `pattern_cell`, `target_cell`: GDS cells to read.
- `pattern_layers`, `target_layers`: layer/datatype pairs such as `"1:0"`.
- `rotation`, `mirror`, `reverse`: enabled transforms and result orientation.
- `unit`: GDS unit scale.
- `true_corner`: optional strict internal-corner filtering.
- `exact_match`: optional exact geometry verification.
- `edge_move`: optional edge-move specification file.

## Notes for Reviewers

- Use an out-of-source build in `build/`.
- Run examples from `build/` so the checked-in relative YAML paths resolve correctly.
- Some large generated scalability data may be left untracked depending on the artifact packaging step.
