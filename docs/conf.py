"""Sphinx configuration for panasm's documentation."""
from importlib.metadata import version as installed_version

project = "panasm"
author = "Robert Smallshire"
copyright = "2026, Robert Smallshire"
release = version = installed_version("panasm")

extensions = ["myst_parser"]
root_doc = "index"
exclude_patterns = ["_build"]
myst_heading_anchors = 3
highlight_language = "none"

html_theme = "furo"
html_title = f"panasm {release}"
html_baseurl = "https://rob-smallshire.github.io/panasm/"
