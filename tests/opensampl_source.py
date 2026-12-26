"""Source for contracts that cross the OpenSampl app's feature modules."""

import re

# Keep view and event routing in execution order. A few contracts check relative
# ordering, for example that a modal can consume a pad before note dispatch.
APP_MODULES = (
    "app",
    "grid_editing",
    "file_browser",
    "sample_files",
    "sample_editing",
    "offline_sample_edit",
    "sample_recording",
    "voice",
    "preview_player",
    "sequence_kits",
    "sequences",
    "instruments",
    "settings",
    "mixer_controls",
    "arranger_editing",
    "project_dialogs",
    "display",
    "display_overlays",
    "flexer_page",
    "automation_page",
    "display_chrome",
    "eq_editor",
    "page_levels",
    "page_main",
    "page_sample_edit",
    "page_sequencer",
    "page_mixer",
    "page_browser",
    "page_sampler",
    "page_arranger",
    "page_pad_fx",
    "page_projects",
    "file_list_view",
    "lights",
    "arrangement_model",
    "audio_cache",
    "automation",
    "mix_export",
    "platform_io",
    "service",
    "commands",
    "surface",
    "surface_dialogs",
    "surface_flexer",
    "surface_mixer",
    "surface_sequence",
    "surface_sample_edit",
    "surface_pads",
    "surface_global",
    "surface_arranger",
    "surface_page_controls",
    "surface_page_buttons",
    "surface_actions",
    "surface_encoder",
    "audio_voice_source",
    "audio_voice_inserts",
    "audio",
    "audio_transport",
    "audio_levels",
    "audio_flexer",
    "audio_voices",
    "audio_arrangement",
    "audio_inserts",
    "audio_output",
    "audio_recording",
)

def read_app_sources(app_path):
    directory = app_path.parent
    sources = [directory / f"opensampl_{module}.cpp" for module in APP_MODULES]
    sources += [directory / name for name in (
        "page_painter.cpp", "page_painter.h", "insert_painter.cpp", "opensampl_surface_controls.h",
    )]
    sources += sorted(directory.glob("legacy_*_frame.h"))
    return "\n".join(path.read_text() for path in sources)


def read_app_header(header_path):
    """Read the application declaration and its feature state definitions."""
    source = header_path.read_text()
    names = re.findall(r'#include "opensampl/(\w+_state\.h|sample_voice\.h)"', source)
    dependencies = [header_path.with_name(name) for name in names]
    return "\n".join([source] + [path.read_text() for path in dependencies])
