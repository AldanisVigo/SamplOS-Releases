"""Source for app-level contracts that span the audio and surface modules."""

def read_app_sources(app_path):
    paths = (
        app_path,
        app_path.with_name("opensampl_surface.cpp"),
        app_path.with_name("opensampl_audio.cpp"),
    )
    return "\n".join(path.read_text() for path in paths)
