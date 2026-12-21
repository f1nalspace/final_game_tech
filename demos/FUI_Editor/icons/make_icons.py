#!/usr/bin/env python3
# Generates fui_editor_icons.h: the ribbon icons of FUI_Editor, drawn as svg line art and baked into one sheet.
# Needs rsvg-convert and Pillow. Run it from anywhere: python3 demos/FUI_Editor/icons/make_icons.py [--preview preview.png]

import argparse
import io
import os
import subprocess
import sys
import tempfile

from PIL import Image

# Pixel size of one cell of the sheet, twice what the ribbon draws so a 2:1 linear minification averages it cleanly
CELL_SIZE = 64

# Cells per row of the sheet
SHEET_COLUMNS = 8

# Bytes per line of the generated array
BYTES_PER_LINE = 24

# Every icon is drawn on this square grid, white strokes on transparent
VIEW_BOX_SIZE = 24

# Stroke width on that grid
STROKE_WIDTH = 2

# Background and stroke color of the preview, close to the demo's theme
PREVIEW_BACKGROUND = (31, 33, 40, 255)
PREVIEW_INK = (220, 222, 228)

SCRIPT_FOLDER = os.path.dirname(os.path.abspath(__file__))
HEADER_PATH = os.path.join(SCRIPT_FOLDER, "..", "fui_editor_icons.h")

# A floppy disk at full size, reused scaled down by the save variants
FLOPPY = '<path d="M5 3h11l5 5v11a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z"/><path d="M7 3v5h8V3"/><path d="M7 21v-7h10v7"/>'

# The same floppy shrunk into the top left, with the stroke widened so it stays as thick as the rest
SMALL_FLOPPY = '<g transform="scale(0.7)" stroke-width="2.857">' + FLOPPY + '</g>'

# A page with its corner folded
PAGE = '<path d="M14 3H6a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V9z"/><path d="M14 3v6h6"/>'

# Name of the enum value, and the svg shapes on the 24 grid. The order is the order of the cells
ICONS = [
	("New", PAGE + '<path d="M12 12v6"/><path d="M9 15h6"/>'),
	("Open", '<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M3 11h18"/>'),
	("Reload", '<path d="M20 12a8 8 0 1 1-2.34-5.66"/><path d="M20 4v5h-5"/>'),
	("Save", FLOPPY),
	("SaveAs", SMALL_FLOPPY + '<path d="M18 11l3 3-7 7h-3v-3z"/>'),
	("SaveAsUtf8", SMALL_FLOPPY + '<circle cx="17" cy="17" r="5"/><path d="M12 17h10"/><path d="M17 12a7.5 7.5 0 0 1 0 10a7.5 7.5 0 0 1 0-10z"/>'),
	("Exit", '<path d="M9 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h4"/><path d="M16 17l5-5-5-5"/><path d="M21 12H9"/>'),
	("Undo", '<path d="M9 14L4 9l5-5"/><path d="M4 9h10.5a5.5 5.5 0 0 1 0 11H11"/>'),
	("Redo", '<path d="M15 14l5-5-5-5"/><path d="M20 9H9.5a5.5 5.5 0 0 0 0 11H13"/>'),
	("Cut", '<circle cx="6.5" cy="18" r="3"/><circle cx="17.5" cy="18" r="3"/><path d="M8.6 15.8L17 3"/><path d="M15.4 15.8L7 3"/>'),
	("Copy", '<rect x="9" y="9" width="12" height="12" rx="2"/><path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/>'),
	("Paste", '<rect x="5" y="4" width="14" height="18" rx="2"/><rect x="8.5" y="2" width="7" height="4" rx="1"/><path d="M9 12h6"/><path d="M9 16h4"/>'),
	("SelectAll", '<rect x="3" y="3" width="18" height="18" rx="2" stroke-dasharray="3 3"/><path d="M8 9h8"/><path d="M8 12h8"/><path d="M8 15h5"/>'),
	("Duplicate", '<rect x="4" y="3" width="16" height="7" rx="2"/><rect x="4" y="14" width="16" height="7" rx="2"/><path d="M12 10v4"/>'),
	("DeleteLine", '<path d="M3 6h18"/><path d="M8 6V4a1 1 0 0 1 1-1h6a1 1 0 0 1 1 1v2"/><path d="M5 6l1 14a2 2 0 0 0 2 2h8a2 2 0 0 0 2-2l1-14"/><path d="M10 11v6"/><path d="M14 11v6"/>'),
	("MoveUp", '<path d="M3 8h9"/><path d="M3 12h9"/><path d="M3 16h9"/><path d="M18 19V5"/><path d="M14 9l4-4 4 4"/>'),
	("MoveDown", '<path d="M3 8h9"/><path d="M3 12h9"/><path d="M3 16h9"/><path d="M18 5v14"/><path d="M14 15l4 4 4-4"/>'),
	("Indent", '<path d="M3 4h18"/><path d="M11 9h10"/><path d="M11 14h10"/><path d="M3 19h18"/><path d="M3 8l4 3.5-4 3.5"/>'),
	("Unindent", '<path d="M3 4h18"/><path d="M11 9h10"/><path d="M11 14h10"/><path d="M3 19h18"/><path d="M7 8l-4 3.5 4 3.5"/>'),
	("Find", '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M15.5 15.5L21 21"/>'),
	("Replace", '<path d="M4 8h13"/><path d="M13 4l4 4-4 4"/><path d="M20 16H7"/><path d="M11 12l-4 4 4 4"/>'),
	("FindNext", '<circle cx="9" cy="9" r="5.5"/><path d="M13 13l3 3"/><path d="M14 20h7"/><path d="M18 17l3 3-3 3"/>'),
	("GoToLine", '<path d="M3 12h12"/><path d="M11 8l4 4-4 4"/><path d="M20 5v14"/>'),
	("LineNumbers", '<path d="M8 3v18"/><path d="M3 6h2"/><path d="M3 12h2"/><path d="M3 18h2"/><path d="M12 6h9"/><path d="M12 12h9"/><path d="M12 18h6"/>'),
	("StatusBar", '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 16h18"/><path d="M6 18h4"/>'),
	("CurrentLine", '<path d="M3 5h18"/><path d="M3 19h18"/><rect x="2" y="10" width="20" height="4" rx="1" fill="white"/>'),
	("Whitespace", '<circle cx="4.5" cy="12" r="1.2" fill="white"/><circle cx="9.5" cy="12" r="1.2" fill="white"/><path d="M13 12h8"/><path d="M18 9l3 3-3 3"/>'),
	("LineEndings", '<path d="M20 5v7a3 3 0 0 1-3 3H5"/><path d="M9 11l-4 4 4 4"/>'),
	("WordWrap", '<path d="M3 6h18"/><path d="M3 12h15a3 3 0 0 1 0 6h-4"/><path d="M16 16l-2 2 2 2"/><path d="M3 18h7"/>'),
	("Lexer", '<path d="M8 6l-6 6 6 6"/><path d="M16 6l6 6-6 6"/><path d="M14 4l-4 16"/>'),
	("ReadOnly", '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>'),
	("Interactive", '<path d="M5 3l14 7-6 2-2 6z"/><path d="M13 12l6 6"/>'),
	("Overwrite", '<path d="M3 20h18"/><rect x="9" y="4" width="7" height="12" rx="1" fill="white"/><path d="M4 16V8"/>'),
	("AutoIndent", '<path d="M4 5v6a3 3 0 0 0 3 3h12"/><path d="M15 10l4 4-4 4"/>'),
	("IndentWithBlanks", '<path d="M3 11v6h18v-6"/><circle cx="8" cy="7" r="1.2" fill="white"/><circle cx="12" cy="7" r="1.2" fill="white"/><circle cx="16" cy="7" r="1.2" fill="white"/>'),
	("ByteOrderMark", '<path d="M20.6 13.4l-7.2 7.2a2 2 0 0 1-2.8 0L3 13V3h10l7.6 7.6a2 2 0 0 1 0 2.8z"/><circle cx="7.5" cy="7.5" r="1.5" fill="white"/>'),
	("Verify", PAGE + '<path d="M9 15l2 2 4-4"/>'),
	("CountMatches", '<path d="M18 4H6l6 8-6 8h12"/>'),
	("MarkChanged", '<rect x="3" y="9" width="3" height="6" fill="white"/><path d="M10 6h11"/><path d="M10 12h11"/><path d="M10 18h11"/>'),
	("ChangeLine", '<path d="M17 3l4 4L8 20H4v-4z"/><path d="M14 6l4 4"/>'),
	("Top", '<path d="M5 4h14"/><path d="M12 20V8"/><path d="M7 13l5-5 5 5"/>'),
	("Bottom", '<path d="M5 20h14"/><path d="M12 4v12"/><path d="M7 11l5 5 5-5"/>'),
	("JumpUp", '<path d="M7 11l5-5 5 5"/><path d="M7 18l5-5 5 5"/>'),
	("JumpDown", '<path d="M7 6l5 5 5-5"/><path d="M7 13l5 5 5-5"/>'),
]


def MakeSvg(shapes):
	header = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {0} {0}" fill="none" stroke="white" stroke-width="{1}" stroke-linecap="round" stroke-linejoin="round">'.format(VIEW_BOX_SIZE, STROKE_WIDTH)
	return header + shapes + '</svg>'


def RenderIcon(name, shapes, folder):
	svgPath = os.path.join(folder, name + ".svg")
	pngPath = os.path.join(folder, name + ".png")
	with open(svgPath, "w") as svgFile:
		svgFile.write(MakeSvg(shapes))
	subprocess.run(["rsvg-convert", "-w", str(CELL_SIZE), "-h", str(CELL_SIZE), "-o", pngPath, svgPath], check=True)
	rendered = Image.open(pngPath).convert("RGBA")
	alpha = rendered.getchannel("A")
	return alpha


def BuildSheet():
	rowCount = (len(ICONS) + SHEET_COLUMNS - 1) // SHEET_COLUMNS
	sheet = Image.new("L", (SHEET_COLUMNS * CELL_SIZE, rowCount * CELL_SIZE), 0)
	with tempfile.TemporaryDirectory() as folder:
		for iconIndex, (name, shapes) in enumerate(ICONS):
			coverage = RenderIcon(name, shapes, folder)
			column = iconIndex % SHEET_COLUMNS
			row = iconIndex // SHEET_COLUMNS
			sheet.paste(coverage, (column * CELL_SIZE, row * CELL_SIZE))
	return sheet


def WritePreview(sheet, path):
	preview = Image.new("RGBA", sheet.size, PREVIEW_BACKGROUND)
	ink = Image.new("RGBA", sheet.size, PREVIEW_INK + (255,))
	preview.paste(ink, (0, 0), sheet)
	preview.save(path)


def WriteHeader(sheet):
	pngBuffer = io.BytesIO()
	sheet.save(pngBuffer, format="PNG", optimize=True)
	pngBytes = pngBuffer.getvalue()

	lines = []
	lines.append("// Generated by icons/make_icons.py, do not edit: change the shapes there and run it again.")
	lines.append("#ifndef FUI_EDITOR_ICONS_H")
	lines.append("#define FUI_EDITOR_ICONS_H")
	lines.append("")
	lines.append("//! Every icon of the sheet, in the order of its cells")
	lines.append("typedef enum DemoIcon {")
	for iconIndex, (name, shapes) in enumerate(ICONS):
		suffix = " = 0," if iconIndex == 0 else ","
		lines.append("\tDemoIcon_" + name + suffix)
	lines.append("\t//! How many icons there are")
	lines.append("\tDemoIcon_Count,")
	lines.append("} DemoIcon;")
	lines.append("")
	lines.append("//! Pixel size of one cell of the sheet")
	lines.append("#define DEMO_ICON_CELL_SIZE {0}".format(CELL_SIZE))
	lines.append("")
	lines.append("//! Cells per row of the sheet")
	lines.append("#define DEMO_ICON_SHEET_COLUMNS {0}".format(SHEET_COLUMNS))
	lines.append("")
	lines.append("//! Pixel size of the whole sheet")
	lines.append("#define DEMO_ICON_SHEET_WIDTH {0}".format(sheet.size[0]))
	lines.append("#define DEMO_ICON_SHEET_HEIGHT {0}".format(sheet.size[1]))
	lines.append("")
	lines.append("//! The sheet as a png of one channel: how much of every pixel the white line art covers")
	lines.append("static const unsigned char g_demoIconSheetPng[{0}] = {{".format(len(pngBytes)))
	for start in range(0, len(pngBytes), BYTES_PER_LINE):
		chunk = pngBytes[start:start + BYTES_PER_LINE]
		lines.append("\t" + ", ".join("0x{0:02X}".format(value) for value in chunk) + ",")
	lines.append("};")
	lines.append("")
	lines.append("#endif // FUI_EDITOR_ICONS_H")
	lines.append("")
	with open(HEADER_PATH, "w", newline="\n") as headerFile:
		headerFile.write("\n".join(lines))
	return len(pngBytes)


def Main():
	parser = argparse.ArgumentParser(description="Generates fui_editor_icons.h from the icon shapes in this script")
	parser.add_argument("--preview", help="also writes the sheet on a dark background to this png")
	arguments = parser.parse_args()

	sheet = BuildSheet()
	pngSize = WriteHeader(sheet)
	if arguments.preview:
		WritePreview(sheet, arguments.preview)
	print("{0} icons, sheet {1}x{2}, {3} png bytes -> {4}".format(len(ICONS), sheet.size[0], sheet.size[1], pngSize, os.path.normpath(HEADER_PATH)))
	return 0


if __name__ == "__main__":
	sys.exit(Main())
