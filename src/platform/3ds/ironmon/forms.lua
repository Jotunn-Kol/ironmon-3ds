-- ironmon-3ds: BizHawk's forms.* (pop-up windows) for a 320x240 touch screen.
--
-- BizHawk opens real windows; the 3DS has one small screen. Each pop-up is re-laid out as a
-- full-screen touch list instead (Kol's call, 2026-12-19): controls are read in the order the
-- tracker placed them (top to bottom, left to right), one row per line of the original window,
-- stretched to the screen width with finger-sized targets. Long pop-ups scroll by dragging.
-- Text boxes open the system keyboard; dropdowns open a scrollable, searchable list; forms.openfile
-- opens a file browser. The tracker's Lua is not changed.
--
-- Loaded by bizhawk-shim.c with one argument: a table of host helpers (h.*). Returns the table the
-- host drives each frame (M.frame, M.keyboardDone, M.active).
--
-- This Source Code Form is subject to the terms of the Mozilla Public
-- License, v. 2.0. If a copy of the MPL was not distributed with this
-- file, You can obtain one at http://mozilla.org/MPL/2.0/.

local h = ...
local forms = forms -- the shim's table: names not defined here stay logged no-op stubs

local SCREEN_W, SCREEN_H = 320, 240
local BAR_H = 24     -- title bar
local PAD = 6        -- outer margin and gap between controls in a row
local ROW_GAP = 5    -- gap between rows
local LINE_H = 15    -- one line of text
local CTRL_H = 26    -- buttons, text boxes, dropdowns, checkboxes
local LIST_ROW_H = 26
local FONT = 12
local DRAG_START = 6 -- pixels of movement before a touch becomes a scroll

local COLOR = {
	bg = 0xFF1C1F24, bar = 0xFF2B313C, text = 0xFFE8E8E8, dim = 0xFF8A9099,
	btn = 0xFF3A4250, btnEdge = 0xFF5C6678, field = 0xFF0F1114, fieldEdge = 0xFF4A5260,
	accent = 0xFFFFC107, check = 0xFF4CAF50, sel = 0xFF34506E, rowAlt = 0xFF22262C, bad = 0xFFE57373,
}

local S = {
	nextId = 1,
	objects = {},   -- id -> form or control
	formOrder = {}, -- form ids, oldest first; the newest open one is shown
	dirty = true,   -- layout must be recomputed
	layout = nil,
	scroll = 0,
	view = nil,     -- "form" | "picker" | "files": resets scroll when it changes
	touch = nil,    -- { x, y, scroll, moved }
	hits = {},      -- tap targets recorded by the last draw: { x, y, w, h, fn }
	picker = nil,   -- dropdown list: { control, filter }
	files = nil,    -- file browser: { title, dir, exts, all, done, result }
	kb = nil,       -- keyboard request waiting for the host: { onDone }
	tasks = {},     -- callbacks that yielded (e.g. waiting in openfile), resumed each frame
	shown = false,  -- whether the overlay currently holds a drawing
}

local M = {}

-- ---------------------------------------------------------------- helpers

local function log(msg) h.log("[forms] " .. msg) end
local function changed() S.dirty = true end

local function truthy(v)
	if type(v) == "string" then return v:lower() == "true" end
	return v == true
end

local function str(v)
	if v == nil then return "" end
	return tostring(v)
end

local measureCache = {}
local function measure(text, bold)
	local key = (bold and "b" or "r") .. text
	local w = measureCache[key]
	if not w then
		w = h.measure(text, FONT, bold == true)
		measureCache[key] = w
	end
	return w
end

-- Cuts text to fit width, adding "..." when cut.
local function ellipsize(text, width, bold)
	text = str(text):gsub("[\r\n]+", " ")
	if measure(text, bold) <= width then return text end
	local chars = {}
	for c in text:gmatch(utf8.charpattern) do chars[#chars + 1] = c end
	local lo, hi = 0, #chars
	while lo < hi do -- longest prefix that fits with the ellipsis
		local mid = (lo + hi + 1) // 2
		if measure(table.concat(chars, "", 1, mid) .. "...", bold) <= width then lo = mid else hi = mid - 1 end
	end
	return table.concat(chars, "", 1, lo) .. "..."
end

-- Word-wraps text into lines no wider than width (explicit newlines are kept).
local function wrap(text, width)
	local lines = {}
	for para in (str(text) .. "\n"):gmatch("(.-)\r?\n") do
		local line = ""
		for word in para:gmatch("%S+") do
			local candidate = line == "" and word or (line .. " " .. word)
			if measure(candidate) <= width or line == "" then
				line = candidate
				if measure(line) > width then -- a single word wider than the line
					lines[#lines + 1] = ellipsize(line, width)
					line = ""
				end
			else
				lines[#lines + 1] = line
				line = word
			end
		end
		lines[#lines + 1] = line
	end
	while #lines > 1 and lines[#lines] == "" do lines[#lines] = nil end
	return lines
end

local function rect(x, y, w, h_, color) h.ovRect(x, y, w, h_, color) end
local function box(x, y, w, h_, fill, edge)
	rect(x, y, w, h_, edge)
	rect(x + 1, y + 1, w - 2, h_ - 2, fill)
end
local function text(x, y, s, color, bold) h.ovText(x, y, s, color or COLOR.text, FONT, bold == true) end
local function textCentered(x, y, w, h_, s, color, bold)
	s = ellipsize(s, w - 8, bold)
	text(x + (w - measure(s, bold)) / 2, y + (h_ - LINE_H) / 2, s, color, bold)
end
local function hit(x, y, w, h_, fn) S.hits[#S.hits + 1] = { x = x, y = y, w = w, h = h_, fn = fn } end

-- Runs a tracker callback as its own coroutine, so it may wait (forms.openfile) without blocking
-- the frame. Errors are logged, never raised into the host.
local function run(fn, ...)
	if type(fn) ~= "function" then return end
	local args = table.pack(...)
	local co = coroutine.create(function()
		local ok, err = xpcall(fn, debug.traceback, table.unpack(args, 1, args.n))
		if not ok then log("callback error: " .. tostring(err)) end
	end)
	local ok, err = coroutine.resume(co)
	if not ok then log("callback error: " .. tostring(err)) end
	if coroutine.status(co) == "suspended" then S.tasks[#S.tasks + 1] = co end
	changed()
end

local function runClicks(c)
	for _, fn in ipairs(c.clicks) do run(fn) end
end

-- ---------------------------------------------------------------- model

local function newId()
	local id = S.nextId
	S.nextId = id + 1
	return id
end

local function topForm()
	for i = #S.formOrder, 1, -1 do
		local f = S.objects[S.formOrder[i]]
		if f and f.visible then return f end
	end
	return nil
end

local function itemsFrom(items, sort)
	local list = {}
	if type(items) == "table" then
		for _, v in pairs(items) do list[#list + 1] = str(v) end
	end
	if sort ~= false then
		table.sort(list, function(a, b)
			local la, lb = a:lower(), b:lower()
			if la == lb then return a < b end
			return la < lb
		end)
	end
	return list
end

local function addControl(formId, kind, c)
	local f = S.objects[tonumber(formId) or -1]
	if not f or f.kind ~= "form" then
		log(kind .. ": no such form " .. str(formId))
		return 0
	end
	c.id = newId()
	c.kind = kind
	c.form = f.id
	c.text = str(c.text)
	c.clicks = {}
	c.visible = true
	c.enabled = true
	c.props = {}
	c.x, c.y = tonumber(c.x) or 0, tonumber(c.y) or 0
	c.w, c.h = tonumber(c.w), tonumber(c.h)
	S.objects[c.id] = c
	f.controls[#f.controls + 1] = c.id
	changed()
	return c.id
end

local function removeForm(id)
	local f = S.objects[id]
	if not f or f.kind ~= "form" then return false end
	for _, cid in ipairs(f.controls) do S.objects[cid] = nil end
	S.objects[id] = nil
	for i = #S.formOrder, 1, -1 do
		if S.formOrder[i] == id then table.remove(S.formOrder, i) end
	end
	if S.picker and S.picker.control.form == id then S.picker = nil end
	changed()
	return true
end

-- ---------------------------------------------------------------- forms.* API (BizHawk 2.9 signatures)

function forms.newform(width, height, title, onclose)
	local id = newId()
	S.objects[id] = {
		id = id, kind = "form", w = tonumber(width) or 0, h = tonumber(height) or 0,
		text = str(title), onclose = onclose, controls = {}, visible = true, props = {},
	}
	S.formOrder[#S.formOrder + 1] = id
	S.scroll = 0
	changed()
	return id
end

function forms.button(form, caption, onclick, x, y, width, height)
	local id = addControl(form, "button", { text = caption, x = x, y = y, w = width, h = height })
	if id ~= 0 and type(onclick) == "function" then table.insert(S.objects[id].clicks, onclick) end
	return id
end

function forms.checkbox(form, caption, x, y)
	return addControl(form, "checkbox", { text = caption, x = x, y = y, checked = false })
end

function forms.dropdown(form, items, x, y, width, height)
	local list = itemsFrom(items, true)
	return addControl(form, "dropdown", { text = list[1] or "", items = list, x = x, y = y, w = width, h = height })
end

function forms.label(form, caption, x, y, width, height, fixedwidth)
	return addControl(form, "label", { text = caption, x = x, y = y, w = width, h = height })
end

function forms.textbox(form, caption, width, height, boxtype, x, y, multiline, fixedwidth, scrollbars)
	return addControl(form, "textbox", {
		text = caption, x = x, y = y, w = width, h = height,
		boxtype = str(boxtype):upper(), multiline = truthy(multiline), maxLength = 0,
	})
end

function forms.pictureBox(form, x, y, width, height)
	return addControl(form, "picture", { text = "", x = x, y = y, w = width, h = height })
end

function forms.addclick(handle, onclick)
	local c = S.objects[tonumber(handle) or -1]
	if c and c.clicks and type(onclick) == "function" then table.insert(c.clicks, onclick) end
end

function forms.destroy(handle)
	return removeForm(tonumber(handle) or -1)
end

function forms.destroyall()
	for i = #S.formOrder, 1, -1 do removeForm(S.formOrder[i]) end
end

function forms.gettext(handle)
	local o = S.objects[tonumber(handle) or -1]
	return o and o.text or ""
end

function forms.settext(handle, caption)
	local o = S.objects[tonumber(handle) or -1]
	if o then
		o.text = str(caption)
		changed()
	end
end

function forms.ischecked(handle)
	local o = S.objects[tonumber(handle) or -1]
	return o ~= nil and o.checked == true
end

local function boolProp(v) return v and "True" or "False" end

function forms.getproperty(handle, property)
	local o = S.objects[tonumber(handle) or -1]
	if not o then return "" end
	local p = str(property)
	if p == "Text" then return o.text end
	if p == "Checked" then return boolProp(o.checked == true) end
	if p == "Visible" then return boolProp(o.visible) end
	if p == "Enabled" then return boolProp(o.enabled ~= false) end
	if p == "Width" then return str(o.w or 0) end
	if p == "Height" then return str(o.h or 0) end
	if p == "Left" then return str(o.x or 0) end
	if p == "Top" then return str(o.y or 0) end
	return o.props[p] ~= nil and str(o.props[p]) or ""
end

function forms.setproperty(handle, property, value)
	local o = S.objects[tonumber(handle) or -1]
	if not o then return end
	local p = str(property)
	if p == "Text" then o.text = str(value)
	elseif p == "Checked" then o.checked = truthy(value)
	elseif p == "Visible" then o.visible = truthy(value)
	elseif p == "Enabled" then o.enabled = truthy(value)
	elseif p == "Width" then o.w = tonumber(value)
	elseif p == "Height" then o.h = tonumber(value)
	elseif p == "Left" then o.x = tonumber(value) or o.x
	elseif p == "Top" then o.y = tonumber(value) or o.y
	elseif p == "MaxLength" then o.maxLength = tonumber(value) or 0
	else o.props[p] = value end
	changed()
end

function forms.setdropdownitems(handle, items, alphabetize)
	local c = S.objects[tonumber(handle) or -1]
	if not c or c.kind ~= "dropdown" then return end
	c.items = itemsFrom(items, alphabetize)
	local keep = false
	for _, v in ipairs(c.items) do
		if v == c.text then keep = true break end
	end
	if not keep then c.text = c.items[1] or "" end
	changed()
end

function forms.getMouseX() return 0 end
function forms.getMouseY() return 0 end

-- Parses a WinForms filter ("GBA File (*.GBA)|*.gba|All files (*.*)|*.*") into the first entry's
-- extensions, lowercase without the dot; nil means "any".
local function filterExtensions(filter)
	local parts = {}
	for part in (str(filter) .. "|"):gmatch("(.-)|") do parts[#parts + 1] = part end
	local pattern = parts[2]
	if not pattern then return nil end
	local exts = {}
	for ext in pattern:gmatch("%*%.([%w_]+)") do exts[#exts + 1] = ext:lower() end
	if #exts == 0 then return nil end
	return exts
end

local function parentDir(dir)
	local p = dir:match("^(.*)/[^/]+/?$")
	if not p or p == "" then return "/" end
	return p
end

-- BizHawk blocks until the user picks a file. Here the calling coroutine waits frame by frame
-- (the tracker's own loop, or a pop-up callback started by run()).
function forms.openfile(filename, initialdirectory, filter)
	if not coroutine.isyieldable() then
		log("openfile called where it cannot wait; returning no file")
		return ""
	end
	local dir = str(initialdirectory):gsub("\\", "/"):gsub("/+$", "")
	if dir == "" or not h.isdir(dir) then dir = "/ironmon" end
	if not h.isdir(dir) then dir = "/" end
	S.files = { title = str(filename) ~= "" and str(filename) or "Choose a file", dir = dir,
		exts = filterExtensions(filter), all = false, done = false, result = "" }
	changed()
	local request = S.files
	while not request.done do coroutine.yield() end
	if S.files == request then S.files = nil end
	changed()
	return request.result
end

-- ---------------------------------------------------------------- keyboard

local function askKeyboard(initial, hint, numeric, multiline, maxLength, onDone)
	if S.kb then return end
	if not h.requestKeyboard(str(initial), str(hint), numeric == true, multiline == true, maxLength or 0) then
		log("no keyboard available")
		return
	end
	S.kb = { onDone = onDone }
end

function M.keyboardDone(result)
	local kb = S.kb
	S.kb = nil
	if kb and result ~= nil then kb.onDone(result) end
	changed()
end

-- ---------------------------------------------------------------- layout (form view)

local function estimateWidth(c)
	if c.w and c.w > 0 then return c.w end
	if c.kind == "label" then return measure(c.text) + 8 end
	if c.kind == "button" then return measure(c.text) + 24 end
	if c.kind == "checkbox" then return measure(c.text) + 30 end
	return 120
end

local function labelFor(form, control)
	-- The label closest above or to the left of a control names it (used as the keyboard hint).
	local best, bestScore
	for _, id in ipairs(form.controls) do
		local o = S.objects[id]
		if o and o.kind == "label" and o.text ~= "" and o.visible then
			local above = control.y - o.y
			if above >= -6 and above <= 40 and o.x <= control.x + 10 then
				local score = above * 4 + math.abs(control.x - o.x)
				if not bestScore or score < bestScore then best, bestScore = o, score end
			end
		end
	end
	return best and best.text or form.text
end

local function computeLayout(form)
	local list = {}
	for _, id in ipairs(form.controls) do
		local c = S.objects[id]
		if c and c.visible then list[#list + 1] = c end
	end
	table.sort(list, function(a, b)
		if a.y ~= b.y then return a.y < b.y end
		if a.x ~= b.x then return a.x < b.x end
		return a.id < b.id
	end)
	-- Group into rows: controls the tracker placed on (about) the same line.
	local rows = {}
	for _, c in ipairs(list) do
		local row = rows[#rows]
		if row and math.abs(c.y - row.y) <= 10 then
			row.items[#row.items + 1] = { c = c }
		else
			rows[#rows + 1] = { y = c.y, items = { { c = c } } }
		end
	end
	-- Lay each row across the screen width, keeping the tracker's width proportions.
	local yPos = PAD
	local fullW = SCREEN_W - 2 * PAD
	for _, row in ipairs(rows) do
		table.sort(row.items, function(a, b) return a.c.x < b.c.x end)
		local n = #row.items
		local avail = fullW - (n - 1) * PAD
		local total = 0
		for _, it in ipairs(row.items) do
			it.weight = math.max(estimateWidth(it.c), 20)
			total = total + it.weight
		end
		local x = PAD
		local rowH = 0
		for i, it in ipairs(row.items) do
			local w = (i == n) and (PAD + fullW - x) or math.floor(avail * it.weight / total)
			it.x, it.w = x, w
			local c = it.c
			if c.kind == "label" then
				it.lines = (n == 1) and wrap(c.text, w) or { ellipsize(c.text, w) }
				it.h = math.max(#it.lines, 1) * LINE_H
			elseif c.kind == "textbox" and c.multiline then
				it.lines = wrap(c.text, w - 10)
				it.h = 3 * LINE_H + 10
			elseif c.kind == "picture" then
				it.h = 2 * LINE_H
			else
				it.h = CTRL_H
			end
			rowH = math.max(rowH, it.h)
			x = x + w + PAD
		end
		row.top, row.h = yPos, rowH
		yPos = yPos + rowH + ROW_GAP
	end
	return { rows = rows, height = yPos + PAD - ROW_GAP }
end

-- ---------------------------------------------------------------- drawing

local function clampScroll(contentH, viewH)
	local maxScroll = math.max(0, contentH - viewH)
	if S.scroll > maxScroll then S.scroll = maxScroll end
	if S.scroll < 0 then S.scroll = 0 end
	return maxScroll
end

local function scrollbar(top, viewH, contentH)
	if contentH <= viewH then return end
	local barH = math.max(16, viewH * viewH // contentH)
	local y = top + (viewH - barH) * S.scroll // (contentH - viewH)
	rect(SCREEN_W - 3, y, 3, barH, COLOR.dim)
end

local function titleBar(title, onClose)
	rect(0, 0, SCREEN_W, BAR_H, COLOR.bar)
	text(PAD, (BAR_H - LINE_H) // 2, ellipsize(title, SCREEN_W - 40 - PAD, true), COLOR.text, true)
	-- close button
	rect(SCREEN_W - 34, 0, 34, BAR_H, 0xFF3C2A2E)
	textCentered(SCREEN_W - 34, 0, 34, BAR_H, "X", COLOR.text, true)
	hit(SCREEN_W - 40, 0, 40, BAR_H + 4, onClose)
end

local function chevron(x, y, color) -- small downward triangle, 9 px wide
	for i = 0, 4 do rect(x + i, y + i, 9 - 2 * i, 1, color) end
end

local function drawControl(form, it, y)
	local c, x, w = it.c, it.x, it.w
	local enabled = c.enabled ~= false
	local fg = enabled and COLOR.text or COLOR.dim
	if c.kind == "label" then
		local color = #c.clicks > 0 and COLOR.accent or fg
		for i, line in ipairs(it.lines) do text(x, y + (i - 1) * LINE_H, line, color) end
		if #c.clicks > 0 and enabled then hit(x, y, w, it.h, function() runClicks(c) end) end
	elseif c.kind == "button" then
		box(x, y, w, it.h, enabled and COLOR.btn or COLOR.field, COLOR.btnEdge)
		textCentered(x, y, w, it.h, c.text, fg)
		if enabled then hit(x, y, w, it.h, function() runClicks(c) end) end
	elseif c.kind == "checkbox" then
		local bs = 18
		local by = y + (it.h - bs) // 2
		box(x, by, bs, bs, COLOR.field, COLOR.fieldEdge)
		if c.checked then rect(x + 4, by + 4, bs - 8, bs - 8, COLOR.check) end
		text(x + bs + 6, y + (it.h - LINE_H) // 2, ellipsize(c.text, w - bs - 6), fg)
		if enabled then
			hit(x, y, w, it.h, function()
				c.checked = not c.checked
				changed()
				runClicks(c)
			end)
		end
	elseif c.kind == "textbox" then
		box(x, y, w, it.h, COLOR.field, COLOR.fieldEdge)
		if c.multiline then
			local lines = wrap(c.text, w - 10)
			for i = 1, math.min(#lines, 3) do text(x + 5, y + 5 + (i - 1) * LINE_H, lines[i], fg) end
		else
			text(x + 5, y + (it.h - LINE_H) // 2, ellipsize(c.text, w - 10), fg)
		end
		if enabled then
			hit(x, y, w, it.h, function()
				runClicks(c)
				local numeric = c.boxtype == "UNSIGNED" or c.boxtype == "SIGNED"
				askKeyboard(c.text, labelFor(form, c), numeric, c.multiline, c.maxLength, function(result)
					c.text = result
				end)
			end)
		end
	elseif c.kind == "dropdown" then
		box(x, y, w, it.h, COLOR.field, COLOR.fieldEdge)
		text(x + 5, y + (it.h - LINE_H) // 2, ellipsize(c.text, w - 26), fg)
		chevron(x + w - 15, y + it.h // 2 - 2, fg)
		if enabled then
			hit(x, y, w, it.h, function()
				runClicks(c)
				S.picker = { control = c, filter = "", hint = labelFor(form, c) }
				changed()
			end)
		end
	elseif c.kind == "picture" then
		box(x, y, w, it.h, COLOR.field, COLOR.fieldEdge)
		textCentered(x, y, w, it.h, "(picture not shown on 3DS)", COLOR.dim)
	end
end

local function drawForm(form)
	if S.dirty or S.layoutFor ~= form then
		S.layout = computeLayout(form)
		S.layoutFor = form
		S.dirty = false
	end
	local viewH = SCREEN_H - BAR_H
	clampScroll(S.layout.height, viewH)
	rect(0, 0, SCREEN_W, SCREEN_H, COLOR.bg)
	for _, row in ipairs(S.layout.rows) do
		local y = BAR_H + row.top - S.scroll
		if y + row.h > BAR_H and y < SCREEN_H then
			for _, it in ipairs(row.items) do
				-- items shorter than the row are centred in it
				drawControl(form, it, y + (row.h - it.h) // 2)
			end
		end
	end
	scrollbar(BAR_H, viewH, S.layout.height)
	-- The title bar is drawn last so it covers rows scrolled up beneath it; its hit area wins.
	titleBar(form.text, function()
		removeForm(form.id)
		run(form.onclose)
	end)
end

-- A list view below a title bar and one tool row: used by the dropdown picker and file browser.
local LIST_TOP = BAR_H + CTRL_H + 2 * PAD

local function drawList(entries, isSelected, onPick, emptyText)
	local viewH = SCREEN_H - LIST_TOP
	local contentH = #entries * LIST_ROW_H
	clampScroll(contentH, viewH)
	local first = math.max(1, S.scroll // LIST_ROW_H + 1)
	for i = first, #entries do
		local y = LIST_TOP + (i - 1) * LIST_ROW_H - S.scroll
		if y >= SCREEN_H then break end
		local e = entries[i]
		local bg = isSelected(e) and COLOR.sel or ((i % 2 == 0) and COLOR.rowAlt or COLOR.bg)
		rect(0, y, SCREEN_W, LIST_ROW_H, bg)
		text(PAD + 2, y + (LIST_ROW_H - LINE_H) // 2, ellipsize(e.label, SCREEN_W - 2 * PAD - 8), e.color or COLOR.text)
		hit(0, math.max(y, LIST_TOP), SCREEN_W, LIST_ROW_H, function() onPick(e) end)
	end
	if #entries == 0 then textCentered(0, LIST_TOP + 10, SCREEN_W, LINE_H, emptyText, COLOR.dim) end
	scrollbar(LIST_TOP, viewH, contentH)
end

local function drawPicker()
	local p = S.picker
	local c = p.control
	rect(0, 0, SCREEN_W, SCREEN_H, COLOR.bg)
	local needle = p.filter:lower()
	local entries = {}
	for _, item in ipairs(c.items or {}) do
		if needle == "" or item:lower():find(needle, 1, true) then entries[#entries + 1] = { label = item } end
	end
	drawList(entries, function(e) return e.label == c.text end, function(e)
		c.text = e.label
		S.picker = nil
		changed()
	end, "No matches")
	-- tool row: search field (opens the keyboard) + clear
	rect(0, BAR_H, SCREEN_W, LIST_TOP - BAR_H, COLOR.bg)
	local y = BAR_H + PAD
	local clearW = p.filter ~= "" and 60 or 0
	local fieldW = SCREEN_W - 2 * PAD - (clearW > 0 and clearW + PAD or 0)
	box(PAD, y, fieldW, CTRL_H, COLOR.field, COLOR.fieldEdge)
	if p.filter == "" then
		text(PAD + 5, y + (CTRL_H - LINE_H) // 2, "Search (tap to type)", COLOR.dim)
	else
		text(PAD + 5, y + (CTRL_H - LINE_H) // 2, ellipsize(p.filter, fieldW - 10), COLOR.text)
	end
	hit(PAD, y, fieldW, CTRL_H, function()
		askKeyboard(p.filter, "Search " .. p.hint, false, false, 0, function(result)
			p.filter = result
			S.scroll = 0
		end)
	end)
	if clearW > 0 then
		local x = SCREEN_W - PAD - clearW
		box(x, y, clearW, CTRL_H, COLOR.btn, COLOR.btnEdge)
		textCentered(x, y, clearW, CTRL_H, "Clear")
		hit(x, y, clearW, CTRL_H, function()
			p.filter = ""
			S.scroll = 0
		end)
	end
	titleBar(p.hint, function()
		S.picker = nil
		changed()
	end)
end

local function hasExtension(name, exts)
	local ext = name:match("%.([^./]+)$")
	if not ext then return false end
	ext = ext:lower()
	for _, e in ipairs(exts) do
		if e == ext then return true end
	end
	return false
end

local function drawFiles()
	local f = S.files
	rect(0, 0, SCREEN_W, SCREEN_H, COLOR.bg)
	if not f.entries or f.entriesFor ~= f.dir .. tostring(f.all) then
		local names = h.listdir(f.dir) or {}
		local dirs, files = {}, {}
		for _, name in ipairs(names) do
			local path = (f.dir == "/" and "" or f.dir) .. "/" .. name
			if h.isdir(path) then
				dirs[#dirs + 1] = { label = name .. "/", path = path, isDir = true, color = COLOR.accent }
			elseif f.all or not f.exts or hasExtension(name, f.exts) then
				files[#files + 1] = { label = name, path = path }
			end
		end
		local function byLabel(a, b) return a.label:lower() < b.label:lower() end
		table.sort(dirs, byLabel)
		table.sort(files, byLabel)
		f.entries = dirs
		for _, e in ipairs(files) do f.entries[#f.entries + 1] = e end
		f.entriesFor = f.dir .. tostring(f.all)
	end
	drawList(f.entries, function() return false end, function(e)
		if e.isDir then
			f.dir = e.path
			S.scroll = 0
		else
			f.result = e.path
			f.done = true
		end
		changed()
	end, "No matching files here")
	-- tool row: Up, current folder, All files toggle
	rect(0, BAR_H, SCREEN_W, LIST_TOP - BAR_H, COLOR.bg)
	local y = BAR_H + PAD
	local upW, allW = 44, f.exts and 70 or 0
	box(PAD, y, upW, CTRL_H, COLOR.btn, COLOR.btnEdge)
	textCentered(PAD, y, upW, CTRL_H, "Up")
	hit(PAD, y, upW, CTRL_H, function()
		f.dir = parentDir(f.dir)
		S.scroll = 0
	end)
	local pathX = PAD + upW + PAD
	local pathW = SCREEN_W - pathX - PAD - (allW > 0 and allW + PAD or 0)
	-- show the end of the path, which is the informative part
	local shown = f.dir
	while measure(shown) > pathW and #shown > 4 do shown = "..." .. shown:sub(5) end
	text(pathX, y + (CTRL_H - LINE_H) // 2, shown, COLOR.dim)
	if allW > 0 then
		local x = SCREEN_W - PAD - allW
		box(x, y, allW, CTRL_H, f.all and COLOR.sel or COLOR.btn, COLOR.btnEdge)
		textCentered(x, y, allW, CTRL_H, f.all and "Filtered" or "All files")
		hit(x, y, allW, CTRL_H, function()
			f.all = not f.all
			S.scroll = 0
		end)
	end
	titleBar(f.title, function()
		f.result = ""
		f.done = true
		changed()
	end)
end

-- ---------------------------------------------------------------- per-frame entry point

local function currentView()
	if S.files then return "files" end
	if S.picker then return "picker" end
	if topForm() then return "form" end
	return nil
end

local function tap(x, y)
	for i = #S.hits, 1, -1 do -- last drawn = on top
		local t = S.hits[i]
		if x >= t.x and x < t.x + t.w and y >= t.y and y < t.y + t.h then
			if t.fn then t.fn() end
			return
		end
	end
end

local function handleTouch(down, x, y)
	local t = S.touch
	if down then
		if not t then
			S.touch = { x = x, y = y, scroll = S.scroll, moved = false }
		else
			local dy = y - t.y
			if t.moved or math.abs(dy) > DRAG_START or math.abs(x - t.x) > DRAG_START then
				t.moved = true
				S.scroll = t.scroll - dy
			end
		end
	elseif t then
		S.touch = nil
		if not t.moved then tap(t.x, t.y) end
	end
end

-- Called by the host once per frame, after the tracker's own frame. down/x/y: the touch screen in
-- bottom-screen pixels. Returns true while a pop-up owns the touch screen.
function M.frame(down, x, y)
	-- Resume callbacks that are waiting (e.g. in forms.openfile).
	if #S.tasks > 0 then
		local still = {}
		for _, co in ipairs(S.tasks) do
			local ok, err = coroutine.resume(co)
			if not ok then log("callback error: " .. tostring(err)) end
			if coroutine.status(co) == "suspended" then still[#still + 1] = co end
		end
		S.tasks = still
	end

	local view = currentView()
	if not view then
		if S.shown then
			h.ovClear()
			S.shown = false
		end
		S.touch, S.view = nil, nil
		return false
	end
	if view ~= S.view then
		S.view, S.scroll, S.touch = view, 0, nil
	end

	-- While the system keyboard is up, the pop-up stays drawn but ignores touches.
	if not S.kb then handleTouch(down, x, y) end
	view = currentView() -- a tap may have closed it
	if view ~= S.view then S.view, S.scroll = view, 0 end

	h.ovClear()
	S.hits = {}
	if view == "files" then
		drawFiles()
	elseif view == "picker" then
		drawPicker()
	elseif view == "form" then
		drawForm(topForm())
	else
		S.shown = false
		return false
	end
	S.shown = true
	return true
end

function M.active()
	return currentView() ~= nil
end

return M
