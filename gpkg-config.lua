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

local chunk, err = loadfile(arg[1], "t", env)
check(chunk, err)

local ok, config = pcall(chunk)
check(ok, config)

check(
  type(config) == "table",
  "expected return { packages = {...} }"
)

for key in pairs(config) do
  check(
    key == "packages",
    "unknown option " .. tostring(key)
  )
end

local list = config.packages

check(type(list) == "table", "packages must be an array")

local count = 0

for key in pairs(list) do
  count = count + 1

  check(
    math.type(key) == "integer" and
    key > 0 and key <= 1024,
    "invalid package index"
  )
end

for i = 1, count do
  local name = list[i]

  check(
    type(name) == "string" and
    #name < 64 and
    name ~= "repo" and
    name:match("^[a-zA-Z0-9_+][a-zA-Z0-9_+%.%-]*$"),
    "invalid packages[" .. i .. "]"
  )
end

for i = 1, count do
  print(list[i])
end
