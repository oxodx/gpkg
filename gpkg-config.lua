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

local result = {}
local seen = {}
local active = {}
local loaded = {}

local function array(t, label)
  if t == nil then
    return {}
  end

  check(type(t) == "table", label .. " must be an array")

  local n = 0

  for k in pairs(t) do
    n = n + 1

    check(
      math.type(k) == "integer" and
      k >= 1 and k <= 1024,
      label .. " has an invalid index"
    )
  end

  for i = 1, n do
    check(t[i] ~= nil, label .. " contains a gap")
  end

  return t
end

local function merge(path, depth)
  check(
    depth <= 32 and not active[path],
    "import cycle or depth limit at " .. path
  )

  if loaded[path] then
    return
  end

  active[path] = true

  local chunk, err = loadfile(path, "t", env)
  check(chunk, err)

  local ok, module = pcall(chunk)
  check(ok, module)

  check(
    type(module) == "table",
    path .. " must return a table"
  )

  for key in pairs(module) do
    check(
      key == "imports" or
      key == "packages" or
      key == "environment",
      path .. " unknown option " .. tostring(key)
    )
  end

  local environment = module.environment

  if environment == nil then
    environment = {}
  end

  check(
    type(environment) == "table",
    "invalid environment"
  )

  for key in pairs(environment) do
    check(
      key == "systemPackages",
      "unknown environment option " .. tostring(key)
    )
  end

  check(
    module.imports ~= nil or
    module.packages ~= nil or
    environment.systemPackages ~= nil,
    path .. " has no declarations"
  )

  local directory = path:match("^.*/") or ""

  for _, file in ipairs(array(module.imports, "imports")) do
    check(
      type(file) == "string" and
      file:match("^[%w_%-][%w_./%-]*%.lua$") and
      not file:find("/%.") and
      not file:find("//"),
      "invalid relative import"
    )

    merge(directory .. file, depth + 1)
  end

  local lists = {
    array(module.packages, "packages"),
    array(environment.systemPackages, "systemPackages"),
  }

  for _, list in ipairs(lists) do
    for _, name in ipairs(list) do
      check(
        type(name) == "string" and
        #name < 64 and
        name ~= "repo" and
        name:match("^[a-zA-Z0-9_+][a-zA-Z0-9_+%.%-]*$"),
        path .. " invalid package"
      )

      if not seen[name] then
        seen[name] = true
        result[#result + 1] = name
      end
    end
  end

  active[path] = nil
  loaded[path] = true
end

merge(arg[1], 1)

check(#result <= 1024, "too many packages")

for _, name in ipairs(result) do
  print(name)
end
