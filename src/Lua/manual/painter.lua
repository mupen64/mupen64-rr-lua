--
-- Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

dofile(assert(debug.getinfo(1).source:sub(2):gsub("\\", "/"):match("^(.-)manual/[^/]+$")) .. "test_prelude.lua")

local function color(r, g, b, a)
    return { r = r, g = g, b = b, a = a }
end
local function rect(x, y, w, h)
    return { x = x, y = y, w = w, h = h }
end

local bg = color(0.075, 0.08, 0.10)
local tile_bg = color(0.13, 0.14, 0.16)
local header_bg = color(0.17, 0.18, 0.21)
local edge = color(0.28, 0.29, 0.32)
local text_color = color(0.88, 0.89, 0.90)
local muted = color(0.62, 0.64, 0.67)
local blue = color(0.40, 0.63, 0.72)
local orange = color(0.78, 0.52, 0.30)
local green = color(0.45, 0.68, 0.52)
local purple = color(0.58, 0.50, 0.70)

local colors = {
    text = text_color,
    muted = muted,
    blue = blue,
    orange = orange,
    green = green,
    purple = purple,
    tile_bg = tile_bg,
    header_bg = header_bg,
    edge = edge,
}

local header_style = { size = 13, weight = 700, overflow = "ellipsis" }
local signature_style = { size = 9, wrap = "word", line_height = 1.25 }
local label_style = { size = 10 }
local caption_style = { size = 10, overflow = "ellipsis" }
local body_style = { size = 12 }
local body_center_style = { size = 12, align_x = "center", align_y = "center" }
local body_right_style = { size = 12, align_x = "right" }
local bold_style = { size = 12, weight = 700 }
local italic_style = { size = 12, slant = "italic" }
local decorated_style = { size = 11, underline = true, strikethrough = true, letter_spacing = 0.5 }
local loose_style = { size = 11, line_height = 1.5 }
local wrap_justify_style = { size = 16, weight = 700, align_x = "justify", wrap = "word" }
local wrap_character_style = { size = 16, weight = 700, wrap = "character" }
local overflow_ellipsis_style = { size = 16, overflow = "ellipsis", wrap = "none" }
local overflow_clip_style = { size = 16, overflow = "clip", wrap = "none", clip = true }
local arabic_hit_style = { size = 10, align_x = "right", wrap = "none" }
local arabic_hit_label_style = { size = 9, align_x = "center" }
local arabic_hit_text = "مرحبا بالعالم\nهذا اختبار للنص العربي\nاختبار تحديد موضع المؤشر"
local arabic_hit_indices = {}
do
    local offset = 1
    while offset <= #arabic_hit_text do
        arabic_hit_indices[#arabic_hit_indices + 1] = offset
        local first = string.byte(arabic_hit_text, offset)
        offset = offset + (first < 0x80 and 1 or first < 0xE0 and 2 or first < 0xF0 and 3 or 4)
    end
    arabic_hit_indices[#arabic_hit_indices + 1] = #arabic_hit_text + 1
end

local function draw_text(p, value, r, style, fill)
    p:begin_path()
    p:text(value, r, style)
    p:fill(fill)
end

local generated = painter.new_image(116, 76)
generated:paint(function(q)
    q:clear(color(0.10, 0.105, 0.12))
    q:begin_path()
    q:rect(rect(2, 2, 112, 72))
    q:fill(color(0.18, 0.20, 0.22))
    q:begin_path()
    q:rect(rect(16, 18, 32, 40))
    q:fill(color(0.68, 0.48, 0.32))
    q:begin_path()
    q:circle(rect(56, 16, 44, 44))
    q:fill(color(0.36, 0.62, 0.56))
end)

local rt = painter.new_image(48, 48)
rt:paint(function(q)
    q:clear(color(0.16, 0.18, 0.22))
    q:begin_path()
    q:circle(rect(10, 10, 28, 28))
    q:fill(color(0.78, 0.52, 0.30))
    q:begin_path()
    q:circle(rect(4, 4, 40, 40))
    q:stroke(color(0.40, 0.63, 0.72), { width = 2 })
end)

local nested_rt = painter.new_image(56, 56)
nested_rt:paint(function(q)
    q:clear(color(0.10, 0.11, 0.13))
    q:image(rt, rect(4, 4, 24, 24))
    q:image(rt, rect(28, 4, 24, 24), { opacity = 0.7 })
    q:image(rt, rect(16, 28, 24, 24), { tint = color(0.60, 0.80, 0.70) })
end)

local source_path = cpath .. 'peppers.png'
local loaded = painter.load_image(source_path)
local ninesliced = painter.load_image(cpath .. 'ninesliced.png')
local decoded
local file = io.open(source_path, "rb")
if file then
    local data = file:read("*a")
    file:close()
    decoded = painter.decode_image(data)
end

local TILE_W, TILE_H = 185, 125
local GAP = 0
local MARGIN = 14
local BOTTOM_MARGIN = 40
local HEADER_W = 132
local SCROLLBAR_W = 12
local WHEEL_STEP = 70
local ROW_PITCH = TILE_H + GAP

local COL_HEADER = MARGIN
local COL_FILL = COL_HEADER + HEADER_W + GAP
local COL_STROKE = COL_FILL + TILE_W + GAP
local COL_COMPLEX_A = COL_STROKE + TILE_W + GAP
local COL_COMPLEX_B = COL_COMPLEX_A + TILE_W + GAP

local function area(x, y)
    return rect(x + 24, y + 18, 137, 64)
end

local function square(x, y)
    local side <const> = 64
    return rect(x + (TILE_W - side) / 2, y + 18, side, side)
end

local STROKE_SIMPLE <const> = { width = 2 }

local function animated_stroke(style, time, phase)
    local animated = {}
    for key, value in pairs(style) do
        animated[key] = value
    end
    animated.width = style.width * (0.82 + 0.24 * (0.5 + 0.5 * math.sin(time * 1.7 + phase)))
    if style.dashes then
        animated.dash_offset = (style.dash_offset or 0) + time * 8
    end
    return animated
end

local rows = {}

local function shape_row(name, signature, path, stroke_a, stroke_b)
    rows[#rows + 1] = {
        name = name,
        signature = signature,
        path = path,
        stroke_a = stroke_a,
        stroke_b = stroke_b,
    }
end

local function custom_row(name, signature, tiles)
    rows[#rows + 1] = { name = name, signature = signature, tiles = tiles }
end

shape_row("rect", "rect(r)", function(q, x, y)
    q:rect(area(x, y))
end, { width = 10, join = "miter", miter_limit = 12 }, { width = 5, dashes = { 14, 8 } })

shape_row("round_rect", "round_rect(r, radius)", function(q, x, y)
    q:round_rect(area(x, y), 14)
end, { width = 9, cap = "round", join = "round" }, { width = 5, dashes = { 4, 7 }, cap = "round" })

shape_row("circle", "circle(r)", function(q, x, y)
    q:circle(square(x, y))
end, { width = 10, cap = "round", dashes = { 2, 9 } }, { width = 6, dashes = { 20, 10 }, dash_offset = 6 })

shape_row("polygon", "polygon(points)", function(q, x, y)
    q:polygon({ x + 24, y + 82, x + 92, y + 18, x + 161, y + 82 })
end, { width = 8, join = "bevel", cap = "square" }, { width = 6, dashes = { 16, 6, 4, 6 } })

shape_row("arc", "arc(x, y, radius, start, end)", function(q, x, y)
    q:arc(x + TILE_W / 2, y + 50, 30, -math.pi / 2, math.pi)
end, { width = 10, cap = "round" }, { width = 6, dashes = { 12, 7 } })

shape_row("polyline", "polyline(points)", function(q, x, y)
    q:polyline({ x + 24, y + 72, x + 58, y + 28, x + 92, y + 72, x + 126, y + 28, x + 161, y + 68 })
end, { width = 9, cap = "square", join = "round" }, { width = 5, dashes = { 18, 10 } })

shape_row("cubic_to", "move_to(m) cubic_to(c1, c2, m)", function(q, x, y)
    q:move_to(x + 24, y + 72)
    q:cubic_to(x + 55, y + 16, x + 130, y + 90, x + 161, y + 34)
end, { width = 9, cap = "round", join = "round" }, { width = 5, dashes = { 14, 8 } })

shape_row("quadratic_to", "move_to(m) quadratic_to(c, m)", function(q, x, y)
    q:move_to(x + 24, y + 72)
    q:quadratic_to(x + 92, y + 6, x + 161, y + 66)
end, { width = 9, cap = "round", join = "round" }, { width = 5, dashes = { 14, 8 } })

shape_row("line", "line(x1, y1, x2, y2)", function(q, x, y, mode)
    if mode == "fill" then
        q:move_to(x + 24, y + 78)
        q:line_to(x + 92, y + 20)
        q:line_to(x + 161, y + 78)
    else
        q:line(x + 24, y + 72, x + 161, y + 28)
    end
end, { width = 12, cap = "round" }, { width = 6, dashes = { 14, 8 } })

custom_row("text", "text(value, r, style)", {
    {
        caption = "weight / slant / decorations",
        draw = function(q, x, y)
            local time = os.clock()
            draw_text(q, "bold", rect(x + 15, y + 16, 155, 18),
                { size = 10 + 5 * (0.5 + 0.5 * math.sin(time * 2.0)), weight = 700 }, colors.text)
            draw_text(q, "italic", rect(x + 15, y + 37, 155, 18),
                {
                    size = 10 + 4 * (0.5 + 0.5 * math.sin(time * 2.4 + 1)),
                    slant = "italic",
                    letter_spacing = 2 * (0.5 + 0.5 * math.sin(time * 1.3))
                }, colors.blue)
            draw_text(q, "underline + strike", rect(x + 15, y + 58, 155, 20), decorated_style, colors.orange)
        end,
    },
    {
        caption = "align_x / align_y",
        draw = function(q, x, y)
            draw_text(q, "left", rect(x + 15, y + 16, 155, 18), body_style, colors.text)
            draw_text(q, "center", rect(x + 15, y + 37, 155, 18), body_center_style, colors.green)
            draw_text(q, "right", rect(x + 15, y + 58, 155, 18), body_right_style, colors.purple)
        end,
    },
    {
        caption = "wrap",
        draw = function(q, x, y)
            draw_text(q, "word wrapping needs space", rect(x + 15, y + 12, 155, 34), wrap_justify_style, colors.text)
            draw_text(q, "character wrapping hits edge", rect(x + 15, y + 50, 155, 34), wrap_character_style,
                colors.blue)
        end,
    },
    {
        caption = "overflow / measure_text",
        draw = function(q, x, y)
            draw_text(q, "ellipsis: this line is too wide", rect(x + 15, y + 10, 155, 22), overflow_ellipsis_style,
                colors.orange)
            draw_text(q, "clip: this line is too wide", rect(x + 15, y + 36, 155, 22), overflow_clip_style,
                colors.green)
            local metrics = painter.measure_text("measure me", loose_style, { w = 100, wrap = "word" })
            draw_text(q, string.format("%d line(s), %.0f px", metrics.line_count, metrics.w),
                rect(x + 15, y + 66, 155, 18), label_style, colors.muted)
        end,
    },
})

custom_row("text hit-test", "painter.hittest_text_position(text, x, y, style, options)", {
    {
        caption = "RTL / multiline caret probes",
        draw = function(q, x, y)
            local bounds = rect(x + 15, y + 9, 155, 68)
            draw_text(q, arabic_hit_text, bounds, arabic_hit_style, colors.text)

            local time = os.clock()
            local sweep_width = bounds.w - 24
            local probes = {
                { x = bounds.x + 12 + sweep_width * (0.5 + 0.5 * math.sin(time * 1.1)),       y = bounds.y + 6 },
                { x = bounds.x + 12 + sweep_width * (0.5 + 0.5 * math.sin(time * 1.1 + 2.1)), y = bounds.y + 22 },
                { x = bounds.x + 12 + sweep_width * (0.5 + 0.5 * math.sin(time * 1.1 + 4.2)), y = bounds.y + 38 },
            }
            local caret_colors = { colors.orange, colors.blue, colors.green }
            for i, point in ipairs(probes) do
                local hit = painter.hittest_text_position(arabic_hit_text, point.x - bounds.x, point.y - bounds.y,
                    arabic_hit_style, { w = bounds.w, h = bounds.h, wrap = "none", align_x = "right" })
                if hit.inside then
                    local position = painter.hitest_text_index(arabic_hit_text, hit.index, arabic_hit_style,
                        { w = bounds.w, h = bounds.h, wrap = "none", align_x = "right" })
                    local caret_x = bounds.x + position.x
                    local caret_y = bounds.y + position.y
                    q:begin_path()
                    q:move_to(caret_x, caret_y)
                    q:line_to(caret_x, caret_y + 14)
                    q:stroke(caret_colors[i], { width = 2 })
                end
                draw_text(q, hit.inside and tostring(hit.index) or "-",
                    rect(x + 14 + (i - 1) * 48, y + 83, 40, 14), arabic_hit_label_style, caret_colors[i])
            end
        end,
    },
    {
        caption = "sweeping index to caret",
        draw = function(q, x, y)
            local bounds = rect(x + 15, y + 9, 155, 68)
            draw_text(q, arabic_hit_text, bounds, arabic_hit_style, colors.text)

            local time = os.clock()
            local progress = 0.5 + 0.5 * math.sin(time * 0.9)
            local index_number = 1 + math.floor(progress * (#arabic_hit_indices - 1))
            local index = arabic_hit_indices[index_number]
            local position = painter.hittest_text_index(arabic_hit_text, index, arabic_hit_style,
                { w = bounds.w, h = bounds.h, wrap = "none", align_x = "right" })
            local caret_x = bounds.x + position.x
            local caret_y = bounds.y + position.y
            q:begin_path()
            q:move_to(caret_x, caret_y)
            q:line_to(caret_x, caret_y + 14)
            q:stroke(colors.orange, { width = 2 })
            draw_text(q, tostring(index), rect(x + 60, y + 83, 65, 14), arabic_hit_label_style, colors.orange)
        end,
    },
})

custom_row("fit text", "text(value, r, { fit = true })", {
    {
        caption = "uniform scale to fit",
        draw = function(q, x, y)
            local time = os.clock()
            local width = 48 + (112 * (0.5 + 0.5 * math.sin(time * 2.5)))
            local height = 22 + (62 * (0.5 + 0.5 * math.sin(time * 3.2 + 1.2)))
            local bounds = rect(x + (TILE_W - width) / 2, y + 14 + (68 - height) / 2, width, height)
            q:begin_path()
            q:round_rect(bounds, 6)
            q:fill(color(0.20, 0.24, 0.30, 0.8))
            q:begin_path()
            q:round_rect(bounds, 6)
            q:stroke(colors.blue, { width = 1 })
            draw_text(q, "uniform fit", bounds,
                { size = 28, fit = true, align_x = "center", align_y = "center", wrap = "none" }, colors.text)
        end,
    },
})

custom_row("text antialiasing", "text(value, r, { antialiased = true|false })", {
    {
        caption = "grayscale AA (default)",
        draw = function(q, x, y)
            draw_text(q, "Smooth edges", rect(x + 15, y + 18, 155, 30),
                { size = 22, antialiased = true }, colors.text)
            draw_text(q, "grayscale antialiasing", rect(x + 15, y + 52, 155, 16), label_style, colors.muted)
        end,
    },
    {
        caption = "no AA",
        draw = function(q, x, y)
            draw_text(q, "Sharp edges", rect(x + 15, y + 18, 155, 30),
                { size = 22, antialiased = false }, colors.text)
            draw_text(q, "antialiased = false", rect(x + 15, y + 52, 155, 16), label_style, colors.muted)
        end,
    },
})


custom_row("image", "image(image, destination, options)", {
    {
        caption = "sampling = nearest",
        draw = function(q, x, y)
            q:image(generated, rect(x + 34, y + 16, 116, 76), { sampling = "nearest" })
        end,
    },
    {
        caption = "opacity / tint",
        draw = function(q, x, y)
            local time = os.clock()
            local opacity = 0.35 + 0.65 * (0.5 + 0.5 * math.sin(time * 1.4))
            local tint = color(0.60 + 0.35 * (0.5 + 0.5 * math.sin(time * 1.1)),
                0.45 + 0.40 * (0.5 + 0.5 * math.sin(time * 1.7 + 1)),
                0.55 + 0.35 * (0.5 + 0.5 * math.sin(time * 1.3 + 2)))
            q:image(generated, rect(x + 34, y + 16, 116, 76), { opacity = opacity, tint = tint })
        end,
    },
    {
        caption = "source rectangle",
        draw = function(q, x, y)
            q:image(generated, rect(x + 34, y + 16, 116, 76), { source = rect(20, 10, 75, 55), sampling = "linear" })
        end,
    },
    {
        caption = "load_image / decode_image",
        draw = function(q, x, y)
            local time = os.clock()
            if loaded then
                q:image(loaded, rect(x + 20, y + 28, 66, 52),
                    { opacity = 0.55 + 0.40 * (0.5 + 0.5 * math.sin(time * 1.6)) })
            end
            if decoded then
                q:image(decoded, rect(x + 99, y + 28, 66, 52), {
                    tint = color(0.45 + 0.45 * (0.5 + 0.5 * math.sin(time * 1.2)), 0.70, 0.72),
                })
            end
        end,
    },
})

custom_row("global alpha", "get_alpha() / set_alpha(alpha)", {
    {
        caption = "filled + stroked primitives",
        draw = function(q, x, y)
            local time = os.clock()
            local alpha = 0.15 + 0.85 * (0.5 + 0.5 * math.sin(time * 1.5))
            q:save()
            q:set_alpha(alpha)
            q:begin_path()
            q:rect(rect(x + 32, y + 24, 54, 48))
            q:fill(colors.orange)
            q:begin_path()
            q:circle(rect(x + 73, y + 34, 50, 50))
            q:fill(colors.green)
            q:begin_path()
            q:round_rect(rect(x + 48, y + 20, 92, 66), 10)
            q:stroke(colors.blue, { width = 4 })
            local current_alpha = q:get_alpha()
            q:restore()
            draw_text(q, string.format("alpha %.2f", current_alpha),
                rect(x + 14, y + 91, 157, 14), label_style, colors.muted)
        end,
    },
    {
        caption = "text",
        draw = function(q, x, y)
            local time = os.clock()
            local alpha = 0.15 + 0.85 * (0.5 + 0.5 * math.sin(time * 1.5))
            q:begin_path()
            q:round_rect(rect(x + 24, y + 21, 137, 61), 8)
            q:fill(color(0.22, 0.25, 0.29))
            q:save()
            q:set_alpha(alpha)
            draw_text(q, "Painter alpha", rect(x + 31, y + 31, 125, 24),
                { size = 16, weight = 700, align_x = "center" }, colors.text)
            draw_text(q, "text fades over the panel", rect(x + 30, y + 57, 127, 16),
                { size = 9, align_x = "center" }, colors.blue)
            local current_alpha = q:get_alpha()
            q:restore()
            draw_text(q, string.format("alpha %.2f", current_alpha),
                rect(x + 14, y + 91, 157, 14), label_style, colors.muted)
        end,
    },
    {
        caption = "image",
        draw = function(q, x, y)
            local time = os.clock()
            local alpha = 0.15 + 0.85 * (0.5 + 0.5 * math.sin(time * 1.5))
            q:image(generated, rect(x + 17, y + 27, 64, 42))
            q:save()
            q:set_alpha(alpha)
            q:image(generated, rect(x + 103, y + 27, 64, 42))
            local current_alpha = q:get_alpha()
            q:restore()
            draw_text(q, "opaque", rect(x + 17, y + 74, 64, 14), label_style, colors.muted)
            draw_text(q, string.format("alpha %.2f", current_alpha),
                rect(x + 91, y + 74, 88, 14), label_style, colors.muted)
        end,
    },
})

custom_row("linear gradient", "type='linear_gradient', x0/y0/x1/y1, stops", {
    {
        caption = "horizontal",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0, color = colors.orange },
                    { offset = 1, color = colors.blue },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 24, y + 22, 137, 58), 8)
            q:fill(gradient)
        end,
    },
    {
        caption = "vertical",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 92,
                y0 = y + 18,
                x1 = x + 92,
                y1 = y + 86,
                stops = {
                    { offset = 0, color = colors.green },
                    { offset = 1, color = colors.purple },
                },
            }
            q:begin_path()
            q:circle(rect(x + 53, y + 14, 78, 78))
            q:fill(gradient)
        end,
    },
    {
        caption = "animated angle",
        draw = function(q, x, y)
            local time = os.clock()
            local angle = time * 0.8
            local dx = 65 * math.cos(angle)
            local dy = 32 * math.sin(angle)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 92 - dx,
                y0 = y + 50 - dy,
                x1 = x + 92 + dx,
                y1 = y + 50 + dy,
                stops = {
                    { offset = 0, color = colors.blue },
                    { offset = 1, color = colors.orange },
                },
            }
            q:begin_path()
            q:polygon({ x + 29, y + 78, x + 54, y + 24, x + 132, y + 18, x + 157, y + 75 })
            q:fill(gradient)
        end,
    },
    {
        caption = "three color stops",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0,   color = colors.orange },
                    { offset = 0.5, color = colors.green },
                    { offset = 1,   color = colors.purple },
                },
            }
            q:begin_path()
            q:rect(rect(x + 24, y + 22, 137, 58))
            q:fill(gradient)
        end,
    },
})

custom_row("radial gradient", "type='radial_gradient', center_x/y, radius_x/y, stops", {
    {
        caption = "circular",
        draw = function(q, x, y)
            local gradient = {
                type = "radial_gradient",
                center_x = x + 92,
                center_y = y + 51,
                radius_x = 40,
                radius_y = 40,
                stops = {
                    { offset = 0, color = colors.orange },
                    { offset = 1, color = colors.blue },
                },
            }
            q:begin_path()
            q:circle(rect(x + 48, y + 7, 88, 88))
            q:fill(gradient)
        end,
    },
    {
        caption = "elliptical",
        draw = function(q, x, y)
            local gradient = {
                type = "radial_gradient",
                center_x = x + 92,
                center_y = y + 51,
                radius_x = 68,
                radius_y = 29,
                stops = {
                    { offset = 0, color = colors.green },
                    { offset = 1, color = colors.purple },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 22, y + 24, 140, 54), 24)
            q:fill(gradient)
        end,
    },
    {
        caption = "animated center",
        draw = function(q, x, y)
            local time = os.clock()
            local center_x = x + 70 + 18 * math.sin(time * 1.1)
            local center_y = y + 42 + 9 * math.cos(time * 1.4)
            local radius = 32 + 8 * (0.5 + 0.5 * math.sin(time * 1.7))
            local gradient = {
                type = "radial_gradient",
                center_x = center_x,
                center_y = center_y,
                radius_x = radius,
                radius_y = radius,
                stops = {
                    { offset = 0,    color = colors.orange },
                    { offset = 0.55, color = colors.green },
                    { offset = 1,    color = colors.blue },
                },
            }
            q:begin_path()
            q:rect(rect(x + 24, y + 18, 137, 66))
            q:fill(gradient)
        end,
    },
    {
        caption = "small radius / clamped",
        draw = function(q, x, y)
            local gradient = {
                type = "radial_gradient",
                center_x = x + 92,
                center_y = y + 51,
                radius_x = 24,
                radius_y = 24,
                stops = {
                    { offset = 0, color = colors.text },
                    { offset = 1, color = colors.purple },
                },
            }
            q:begin_path()
            q:rect(rect(x + 24, y + 18, 137, 66))
            q:fill(gradient)
        end,
    },
})

custom_row("gradient stops", "sorted stops, alpha, and clamping", {
    {
        caption = "animated stop positions",
        draw = function(q, x, y)
            local time = os.clock()
            local pulse = 0.5 + 0.5 * math.sin(time * 1.2)
            local first_stop = 0.16 + 0.18 * pulse
            local second_stop = 0.82 - 0.14 * pulse
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0,           color = colors.blue },
                    { offset = first_stop,  color = colors.orange },
                    { offset = second_stop, color = colors.green },
                    { offset = 1,           color = colors.purple },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 24, y + 22, 137, 58), 8)
            q:fill(gradient)
        end,
    },
    {
        caption = "input stops are sorted",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 1,   color = colors.purple },
                    { offset = 0.5, color = colors.green },
                    { offset = 0,   color = colors.orange },
                },
            }
            q:begin_path()
            q:rect(rect(x + 24, y + 22, 137, 58))
            q:fill(gradient)
        end,
    },
    {
        caption = "transparent stop",
        draw = function(q, x, y)
            q:begin_path()
            q:rect(rect(x + 24, y + 22, 137, 58))
            q:fill(colors.blue)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0, color = color(0.78, 0.52, 0.30, 0) },
                    { offset = 1, color = colors.orange },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 24, y + 22, 137, 58), 8)
            q:fill(gradient)
        end,
    },
    {
        caption = "gradient extends past endpoints",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 65,
                y0 = y + 50,
                x1 = x + 120,
                y1 = y + 50,
                stops = {
                    { offset = 0, color = colors.orange },
                    { offset = 1, color = colors.blue },
                },
            }
            q:begin_path()
            q:rect(rect(x + 24, y + 22, 137, 58))
            q:fill(gradient)
        end,
    },
})

custom_row("gradient paints", "reuse gradients with fill and stroke", {
    {
        caption = "fill a shape",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 26,
                y0 = y + 50,
                x1 = x + 159,
                y1 = y + 50,
                stops = {
                    { offset = 0, color = colors.orange },
                    { offset = 1, color = colors.blue },
                },
            }
            q:begin_path()
            q:circle(rect(x + 55, y + 12, 76, 76))
            q:fill(gradient)
        end,
    },
    {
        caption = "stroke a shape",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0, color = colors.green },
                    { offset = 1, color = colors.purple },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 29, y + 25, 127, 50), 12)
            q:stroke(gradient, { width = 8 })
        end,
    },
    {
        caption = "same gradient, fill + stroke",
        draw = function(q, x, y)
            local gradient = {
                type = "linear_gradient",
                x0 = x + 24,
                y0 = y + 50,
                x1 = x + 161,
                y1 = y + 50,
                stops = {
                    { offset = 0,   color = colors.orange },
                    { offset = 0.5, color = colors.green },
                    { offset = 1,   color = colors.blue },
                },
            }
            q:begin_path()
            q:round_rect(rect(x + 31, y + 25, 123, 50), 10)
            q:fill(gradient)
            q:stroke(gradient, { width = 5 })
        end,
    },
    {
        caption = "animated gradient text",
        draw = function(q, x, y)
            local time = os.clock()
            local midpoint = 0.25 + 0.5 * (0.5 + 0.5 * math.sin(time * 1.3))
            local gradient = {
                type = "linear_gradient",
                x0 = x + 18,
                y0 = y + 50,
                x1 = x + 167,
                y1 = y + 50,
                stops = {
                    { offset = 0,        color = colors.orange },
                    { offset = midpoint, color = colors.green },
                    { offset = 1,        color = colors.blue },
                },
            }
            q:begin_path()
            q:text("Gradient", rect(x + 18, y + 30, 149, 40), { size = 28, weight = 700, align_x = "center" })
            q:fill(gradient)
        end,
    },
})

custom_row("render target", "PainterImage:paint(callback)", {
    {
        caption = "nine-sliced image",
        draw = function(q, x, y)
            if ninesliced then
                q:image(ninesliced, rect(x + 24, y + 18, 137, 74), {
                    source = rect(0, 0, 32, 32),
                    center = rect(15, 15, 2, 2),
                    sampling = "nearest",
                })
            end
        end,
    },
    {
        caption = "render target",
        draw = function(q, x, y)
            local time = os.clock()
            q:image(rt, rect(x + 24, y + 16, 48, 48))
            q:image(rt, rect(x + 84, y + 16, 72, 72), {
                opacity = 0.45 + 0.45 * (0.5 + 0.5 * math.sin(time * 1.5)),
            })
            q:image(rt, rect(x + 24, y + 74, 24, 24), {
                tint = color(0.45 + 0.40 * (0.5 + 0.5 * math.sin(time * 1.1)), 0.80, 0.70),
            })
        end,
    },
    {
        caption = "nested render targets",
        draw = function(q, x, y)
            q:image(nested_rt, rect(x + 24, y + 14, 56, 56))
            q:image(nested_rt, rect(x + 92, y + 14, 72, 72), { opacity = 0.85 })
            q:image(nested_rt, rect(x + 24, y + 72, 28, 28), { tint = color(0.75, 0.65, 0.85) })
        end,
    },
})

custom_row("misc", "state, transforms and colors", {
    {
        caption = "save / clip / restore",
        draw = function(q, x, y)
            q:begin_path()
            q:rect(rect(x + 25, y + 22, 135, 52))
            q:stroke(colors.edge, { width = 1 })
            q:save()
            q:clip(rect(x + 26, y + 23, 133, 50))
            q:begin_path()
            q:polyline({ x + 5, y + 66, x + 48, y + 28, x + 91, y + 66, x + 134, y + 28, x + 177, y + 66 })
            q:stroke(colors.orange, { width = 6, cap = "round", join = "round" })
            q:restore()
        end,
    },
    {
        caption = "translate / rotate / scale",
        draw = function(q, x, y)
            local time = os.clock()
            q:save()
            q:translate(x + 92 + 10 * math.sin(time * 1.1), y + 50 + 7 * math.cos(time * 1.4))
            q:rotate(math.pi / 8 + 0.35 * math.sin(time * 0.9))
            q:scale(1.15 + 0.35 * (0.5 + 0.5 * math.sin(time * 1.3)),
                0.65 + 0.30 * (0.5 + 0.5 * math.cos(time * 1.7)))
            local transform = q:get_transform()
            local transform_text = string.format("dx %.1f  dy %.1f\nsx %.2f  sy %.2f",
                transform:dx(), transform:dy(), transform:sx(), transform:sy())
            q:begin_path()
            q:round_rect(rect(-50, -22, 100, 44), 10)
            q:fill(color(0.35 + 0.35 * (0.5 + 0.5 * math.sin(time * 1.2)), 0.63, 0.72))
            q:restore()
            draw_text(q, transform_text, rect(x, y, 157, 28),
                { size = 8, align_x = "left", align_y = "top" }, colors.muted)
        end,
    },
    {
        caption = "hex colors",
        draw = function(q, x, y)
            q:begin_path()
            q:rect(rect(x + 24, y + 18, 64, 32))
            q:fill("#C78550")
            q:begin_path()
            q:rect(rect(x + 97, y + 18, 64, 32))
            q:fill("#5C9E8F80")
            q:begin_path()
            q:round_rect(rect(x + 24, y + 60, 137, 20), 6)
            q:fill("#6BAE84")
            q:begin_path()
            q:rect(rect(x + 24, y + 60, 137, 20))
            q:stroke("#474B52", { width = 1 })
        end,
    },
    {
        caption = "fill then stroke (path reuse)",
        draw = function(q, x, y)
            q:begin_path()
            q:round_rect(rect(x + 30, y + 24, 125, 52), 12)
            q:fill(colors.orange)
            q:stroke(colors.text, { width = 2 })
        end,
    },
})

custom_row("matrix", "edit m11–m32, then set_transform(matrix)", {
    {
        caption = "direct matrix edit",
        draw = function(q, x, y)
            local time = os.clock()
            q:save()
            local matrix = q:get_transform()
            matrix.m11 = 1.1 + 0.16 * math.sin(time * 1.3)
            matrix.m12 = 0.22 + 0.12 * math.cos(time * 1.1)
            matrix.m21 = -0.18 + 0.12 * math.sin(time * 1.5 + 1)
            matrix.m22 = 0.86 + 0.14 * math.cos(time * 1.2)
            matrix.m31 = matrix:dx() + x + TILE_W / 2 + 7 * math.sin(time * 1.1)
            matrix.m32 = matrix:dy() + y + 53 + 5 * math.cos(time * 1.4)
            q:set_transform(matrix)
            q:begin_path()
            q:round_rect(rect(-32, -20, 64, 40), 7)
            q:fill(colors.purple)
            q:restore()
        end,
    },
})

custom_row("misc", "rect({ x = x, y = y, w = ±w, h = ±h })", {
    {
        caption = "negative sizes move the origin",
        draw = function(q, x, y)
            local time = os.clock()
            local width = 76 * math.sin(time * 5)
            local height = 42 * math.cos(time * 5)
            local anchor_x = x + TILE_W / 2
            local anchor_y = y + 50
            local bounds = rect(anchor_x, anchor_y, width, height)

            q:begin_path()
            q:rect(bounds)
            q:fill(color(0.40, 0.63, 0.72, 0.75))
            q:begin_path()
            q:rect(bounds)
            q:stroke(colors.blue, { width = 1 })

            q:begin_path()
            q:circle(rect(anchor_x - 3, anchor_y - 3, 6, 6))
            q:fill(colors.orange)
            draw_text(q, string.format("w = %+.0f, h = %+.0f", width, height),
                rect(x + 15, y + 84, 155, 14), label_style, colors.muted)
        end,
    },
})

local CONTENT_H = MARGIN + #rows * TILE_H + (#rows - 1) * GAP + MARGIN
local scroll_y = 0

local function draw_tile(p, x, y, caption, draw)
    p:begin_path()
    p:rect(rect(x, y, TILE_W, TILE_H))
    p:fill(colors.tile_bg)
    p:begin_path()
    p:rect(rect(x, y, TILE_W, TILE_H))
    p:stroke(colors.edge, { width = 1 })
    draw(p, x, y)
    draw_text(p, caption, rect(x + 10, y + TILE_H - 24, TILE_W - 20, 16), caption_style, colors.muted)
end

local function draw_header_tile(p, x, y, name, signature)
    p:begin_path()
    p:rect(rect(x, y, HEADER_W, TILE_H))
    p:fill(colors.header_bg)
    p:begin_path()
    p:rect(rect(x, y, HEADER_W, TILE_H))
    p:stroke(colors.edge, { width = 1 })
    draw_text(p, name, rect(x + 12, y + 20, HEADER_W - 24, 22), header_style, colors.text)
    draw_text(p, signature, rect(x + 12, y + 48, HEADER_W - 24, 60), signature_style, colors.muted)
end

local function describe_stroke(style)
    local parts = {}
    if style.dashes then
        parts[#parts + 1] = "dashes"
    end
    if style.cap then
        parts[#parts + 1] = style.cap .. " cap"
    end
    if style.join then
        parts[#parts + 1] = style.join .. " join"
    end
    parts[#parts + 1] = "w" .. tostring(style.width)
    return table.concat(parts, " ")
end

local function paint_variant(q, row, x, y, mode)
    q:begin_path()
    row.path(q, x, y, mode)
    local time = os.clock()
    if mode == "fill" then
        q:fill(colors.orange)
    elseif mode == "stroke" then
        q:stroke(colors.blue, animated_stroke(STROKE_SIMPLE, time, 0))
    elseif mode == "complex_a" then
        q:stroke(colors.green, animated_stroke(row.stroke_a, time, 0.8))
    else
        q:stroke(colors.purple, animated_stroke(row.stroke_b, time, 1.6))
    end
end

local function draw_shape_row(p, row, y)
    draw_header_tile(p, COL_HEADER, y, row.name, row.signature)
    draw_tile(p, COL_FILL, y, "fill", function(q, x, ty)
        paint_variant(q, row, x, ty, "fill")
    end)
    draw_tile(p, COL_STROKE, y, "stroke", function(q, x, ty)
        paint_variant(q, row, x, ty, "stroke")
    end)
    draw_tile(p, COL_COMPLEX_A, y, describe_stroke(row.stroke_a), function(q, x, ty)
        paint_variant(q, row, x, ty, "complex_a")
    end)
    draw_tile(p, COL_COMPLEX_B, y, describe_stroke(row.stroke_b), function(q, x, ty)
        paint_variant(q, row, x, ty, "complex_b")
    end)
end

local COLUMNS <const> = { COL_FILL, COL_STROKE, COL_COMPLEX_A, COL_COMPLEX_B }

local function draw_custom_row(p, row, y)
    draw_header_tile(p, COL_HEADER, y, row.name, row.signature)
    for i, tile in ipairs(row.tiles) do
        local x = COLUMNS[i]
        if x then
            draw_tile(p, x, y, tile.caption, tile.draw)
        end
    end
end

local function draw_scrollbar(p, view_w, view_h, max_scroll)
    if max_scroll <= 0 then
        return
    end
    local track_x <const> = view_w - SCROLLBAR_W - 8
    local track_h = view_h - MARGIN - BOTTOM_MARGIN
    if track_h <= 0 then
        return
    end
    local thumb_h <const> = math.max(28, track_h * view_h / CONTENT_H)
    local thumb_y <const> = MARGIN + (track_h - thumb_h) * (scroll_y / max_scroll)

    p:begin_path()
    p:round_rect(rect(track_x, MARGIN, SCROLLBAR_W, track_h), SCROLLBAR_W / 2)
    p:fill(color(1, 1, 1, 0.06))

    p:begin_path()
    p:round_rect(rect(track_x, thumb_y, SCROLLBAR_W, thumb_h), SCROLLBAR_W / 2)
    p:fill(color(1, 1, 1, 0.35))
end

emu.main_window():atmouse(function(ev)
    if not ev.y_wheel then
        return
    end
    ev.y_wheel = -ev.y_wheel
    local max_scroll = math.max(0, CONTENT_H - emu.main_window():size().y + BOTTOM_MARGIN)
    if max_scroll <= 0 then
        return
    end
    local step = ev.y_wheel > 0 and WHEEL_STEP or -WHEEL_STEP
    scroll_y = math.max(0, math.min(max_scroll, scroll_y + step))
end)

local base_size = emu.main_window():size()
emu.main_window():resize(1000, 750)
emu.atstop(function ()
	emu.main_window():resize(base_size.x, base_size.y)
end)

emu.main_window():atpaint(function()
    local p = painter.current()
    local info = emu.main_window():size()
    local view_w, view_h = info.x, info.y
    local max_scroll = math.max(0, CONTENT_H - view_h + BOTTOM_MARGIN)
    if scroll_y > max_scroll then
        scroll_y = max_scroll
    end

    p:clear(bg)

    p:save()
    p:translate(0, -scroll_y)
    for i, row in ipairs(rows) do
        local y = MARGIN + (i - 1) * ROW_PITCH
        if row.tiles then
            draw_custom_row(p, row, y)
        else
            draw_shape_row(p, row, y)
        end
    end
    p:restore()

    draw_scrollbar(p, view_w, view_h, max_scroll)
end)
