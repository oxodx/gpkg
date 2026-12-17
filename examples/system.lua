return {
  imports = {
    "modules/desktop.lua",
    "modules/development.lua",
  },

  environment = {
    systemPackages = {
      "hello",
      "curl",
    },
  },
}
