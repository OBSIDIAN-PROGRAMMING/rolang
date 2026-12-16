-- Tree-sitter highlighting when the rolang parser is installed
-- (~/.local/share/nvim/site/parser/rolang.so, built from
-- editor/tree-sitter in the RoLang repo); the syntax file above is
-- the fallback when it is not.
if pcall(vim.treesitter.language.add, "rolang") then
  pcall(vim.treesitter.start, 0, "rolang")
end

-- RoLang blocks close with one '}': { ... }. Vim's '%' would still count
-- braces inside strings/comments, "{}" format placeholders and ex_lang
-- brace paths ({./file.py}) as block braces, so pair only real code
-- braces instead (syntax highlighting tells us which is which); '%'
-- on any other brace falls back to the normal Vim behaviour.

local function ignored(row, col)
  local name = vim.fn.synIDattr(vim.fn.synID(row, col + 1, 1), "name"):lower()
  return name:find("string", 1, true) ~= nil
    or name:find("comment", 1, true) ~= nil
    or name:find("placeholder", 1, true) ~= nil
    or name:find("bracepath", 1, true) ~= nil
end

-- Every real (code) brace in the buffer, in order.
local function brace_tokens()
  local tokens = {}
  for row, line in ipairs(vim.api.nvim_buf_get_lines(0, 0, -1, false)) do
    local init = 1
    while true do
      local col = line:find("[{}]", init)
      if not col then
        break
      end
      if not ignored(row, col - 1) then
        tokens[#tokens + 1] = { row = row, col = col - 1, char = line:sub(col, col) }
      end
      init = col + 1
    end
  end
  return tokens
end

-- Map "row:col" -> matching brace: one '}' closes one block.
local cached_tick, cached_pairs
local function brace_pairs()
  local tick = vim.api.nvim_buf_get_changedtick(0)
  if cached_tick == tick then
    return cached_pairs
  end
  local pairs = {}
  local stack = {}
  for _, tok in ipairs(brace_tokens()) do
    if tok.char == "{" then
      stack[#stack + 1] = tok
    else
      local open = table.remove(stack)
      if open then
        pairs[open.row .. ":" .. open.col] = { tok.row, tok.col }
        pairs[tok.row .. ":" .. tok.col] = { open.row, open.col }
      end
    end
  end
  cached_tick, cached_pairs = tick, pairs
  return pairs
end

vim.keymap.set("n", "%", function()
  local row, col = unpack(vim.api.nvim_win_get_cursor(0))
  local char = vim.api.nvim_get_current_line():sub(col + 1, col + 1)
  if vim.v.count == 0 and (char == "{" or char == "}") then
    local target = brace_pairs()[row .. ":" .. col]
    if target then
      vim.api.nvim_win_set_cursor(0, target)
      return
    end
  end
  vim.cmd("normal! " .. (vim.v.count > 1 and vim.v.count or "") .. "%")
end, { buffer = true, silent = true, desc = "Match RoLang block brace" })
