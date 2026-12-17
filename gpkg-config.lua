local function check(ok, msg)
  if not ok then
    io.stderr:write("       Error ", arg[1], ": ", tostring(msg), "\n")
    os.exit(1)
  end
end

check(
  _VERSION == "Lua 5.3" or
  _VERSION == "Lua 5.4" or
  _VERSION == "Lua 5.5",
  "requires Lua 5.3 through 5.5"
)

local env = {
  ipairs = ipairs,
  pairs = pairs,
  type = type,
  tostring = tostring,

  table = {
    insert = table.insert,
    sort = table.sort,
  },
}

local wm = nil
local apps = {}
local added = {}

local function executable(name)
  check(
    type(name) == "string" and
    #name <= 62 and
    name:match("^[%w_][%w_.%-]*$"),
    "expected a simple executable name"
  )

  return name
end

local active = {}
local seen = {}
local packages = {}

local function array(t)
  if t == nil then
    return {}
  end

  check(type(t) == "table", "expected an array")

  local count = 0

  for key in pairs(t) do
    check(
      math.type(key) == "integer" and
      key > 0 and key <= 1024,
      "invalid array index"
    )

    count = count + 1
  end

  for i = 1, count do
    check(t[i] ~= nil, "sparse array")
  end

  return t
end

local function merge(path, depth)
  check(
    depth <= 32 and active[path] ~= true,
    "import cycle or depth limit at " .. path
  )

  if active[path] == false then
    return
  end

  active[path] = true

  local chunk, err = loadfile(path, "t", env)
  check(chunk, err)

  local ok, config = pcall(chunk)
  check(ok, config)

  check(
    type(config) == "table",
    path .. " must return a table"
  )

  for key in pairs(config) do
    check(
      key == "packages" or key == "imports" or
      key == "windowManager" or
      key == "autostart",
      path .. " unknown option " .. tostring(key)
    )
  end

  check(
    config.packages ~= nil or config.imports ~= nil or
    config.windowManager ~= nil or
    config.autostart ~= nil,
    path .. " has no declarations"
  )

  local directory = path:match("^.*/") or ""

  for _, file in ipairs(array(config.imports)) do
    check(
      type(file) == "string" and
      file:match("^[%w_%-][%w_./%-]*%.lua$") and
      not file:find("/%.") and
      not file:find("//"),
      "invalid import"
    )

    merge(directory .. file, depth + 1)
  end

  for _, name in ipairs(array(config.packages)) do
    check(
      type(name) == "string" and
      #name < 64 and
      name ~= "repo" and
      name:match("^[a-zA-Z0-9_+][a-zA-Z0-9_+%.%-]*$"),
      path .. " invalid package"
    )

    if not seen[name] then
      packages[#packages + 1] = name
      seen[name] = true
    end
  end

  if config.windowManager ~= nil then
    local name = executable(config.windowManager)

    check(
      not wm or wm == name,
      "conflicting window managers"
    )

    wm = name
  end

  for _, app in ipairs(array(config.autostart)) do
    executable(app)

    if not added[app] then
      apps[#apps + 1] = app
      added[app] = true
    end
  end

  active[path] = false
end

merge(arg[1], 1)

check(#packages <= 1024, "too many packages")

check(
  #apps <= 32 and (wm or #apps == 0),
  "autostart requires a windowManager and allows 32 apps"
)

check(
  not added[wm],
  "window manager already starts automatically"
)

if wm then
  print("@" .. wm)
end

for _, app in ipairs(apps) do
  print(":" .. app)
end

for _, name in ipairs(packages) do
  print(name)
end
