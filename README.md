# Bekon Executor — heart.dll

**Level-7 Roblox executor targeting `RobloxPlayerBeta.exe`**
Manual-map injector · ImGui/DX11 UI · Named pipe script channel

---

## Folder layout

```
BekonExecutor/
├── BUILD_ME.bat                   ← double-click to compile everything
├── download_imgui.ps1             ← auto-downloads ImGui from GitHub
├── executor/
│   └── src/
│       ├── main.cpp               ← BekonExecutor.exe  (ImGui frontend)
│       ├── Injector.h             ← manual-map engine → RobloxPlayerBeta.exe
│       ├── PipeClient.h           ← named-pipe client \\.\pipe\BekonExecutor
│       ├── Auth.h                 ← XOR credential store
│       └── imgui/                 ← full ImGui source (14 files)
└── payload/
    └── src/
        └── dllmain.cpp            ← heart.dll  (Level-7 API payload)
```

---

## Build

### Requirements
- **Windows 10/11 x64**
- **Visual Studio 2022** — install the **"Desktop development with C++"** workload  
  (MSVC compiler, Windows SDK — both included automatically)

### Steps
1. Extract this zip anywhere — `C:\BekonExecutor\` is fine
2. Double-click **`BUILD_ME.bat`**
3. The bat will:
   - Set up the MSVC x64 compiler environment
   - Download ImGui from GitHub into `executor\src\imgui\` if not already there
   - Compile `dist\BekonExecutor.exe`
   - Compile `dist\heart.dll`
4. Both files appear in `dist\`

**Build time: ~30 seconds**

---

## Usage

1. Open Roblox normally and **fully load into a game** (not just the launcher)
2. Run **`BekonExecutor.exe`** as Administrator — log in:
   - `bekon` / `123`
   - `Montan` / `321`
3. Make sure `heart.dll` is in the **same folder** as `BekonExecutor.exe`
4. Click **Inject** — the executor manual-maps `heart.dll` into `RobloxPlayerBeta.exe`
5. After ~3 seconds a **Roblox notification** pops up in-game:
   > **Bekon Executor** — `heart.dll injected | Level 7 | API ready`
6. Paste or write a Lua script in the editor → click **Execute**

---

## Hosting heart.dll on GitHub (auto-update system)

This lets your DLL live on GitHub and be pulled fresh every time someone injects — no manual file transfers, always the latest version.

### Step 1 — Create your GitHub repo

1. Go to [github.com](https://github.com) → **New repository**
2. Name it e.g. `BekonExecutor`
3. Set it to **Public** (required for raw file access without a token)
4. Click **Create repository**

### Step 2 — Push your source code

```bash
git init
git add .
git commit -m "initial"
git branch -M main
git remote add origin https://github.com/YOUR_USERNAME/BekonExecutor.git
git push -u origin main
```

### Step 3 — Create a GitHub Release with heart.dll

After running `BUILD_ME.bat`:

1. Go to your repo → **Releases** → **Draft a new release**
2. Click **Choose a tag** → type `v1.0` → Create tag
3. Drag `dist\heart.dll` into the assets section
4. Click **Publish release**

Your DLL is now live at:
```
https://github.com/YOUR_USERNAME/BekonExecutor/releases/latest/download/heart.dll
```

### Step 4 — Make BekonExecutor.exe auto-download heart.dll

Open `executor\src\Injector.h` and add this function **before** the `ManualMap` function:

```cpp
// ─── Auto-download heart.dll from your GitHub release ───────────────────────
static bool DownloadHeartDLL(const std::wstring& destPath) {
    const wchar_t* url = L"https://github.com/YOUR_USERNAME/BekonExecutor/releases/latest/download/heart.dll";

    HINTERNET hNet = InternetOpenW(L"BekonExecutor/1.0",
        INTERNET_OPEN_TYPE_DIRECT, nullptr, nullptr, 0);
    if (!hNet) return false;

    HINTERNET hUrl = InternetOpenUrlW(hNet, url, nullptr, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (!hUrl) { InternetCloseHandle(hNet); return false; }

    HANDLE hFile = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        InternetCloseHandle(hUrl); InternetCloseHandle(hNet); return false;
    }

    BYTE buf[8192]; DWORD read = 0;
    while (InternetReadFile(hUrl, buf, sizeof(buf), &read) && read > 0)
        WriteFile(hFile, buf, read, &read, nullptr);

    CloseHandle(hFile);
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hNet);
    return true;
}
```

Then at the **top of `Injector.h`** add this include:
```cpp
#include <wininet.h>
```

And add `wininet.lib` to the linker in `BUILD_ME.bat` — it's already there.

Then in `main.cpp`, find the Inject button handler and call it **before** `ManualMap`:

```cpp
// Inside the Inject button click block, before Injector::ManualMap(...)
std::wstring dllPath = /* your DLL path variable */;

// Check if heart.dll exists — if not or if update flag set, download it
if (!std::filesystem::exists(dllPath)) {
    g_Log.push_back("[*] heart.dll not found — downloading from GitHub...");
    if (!Injector::DownloadHeartDLL(dllPath))
        g_Log.push_back("[!] Download failed — check internet / GitHub URL");
}

auto r = Injector::ManualMap(dllPath.c_str(), L"RobloxPlayerBeta.exe", ...);
```

### Step 5 — Updating heart.dll

Whenever you change `dllmain.cpp` and rebuild:

1. Run `BUILD_ME.bat` → get new `dist\heart.dll`
2. Go to your GitHub repo → **Releases** → Edit `v1.0` (or make a new release)
3. Delete the old `heart.dll` asset → upload the new one → **Update release**

Everyone who clicks Inject after that gets the new DLL automatically. No one needs to re-download the exe.

---

## heart.dll API reference

Everything below is available as a Lua global inside any script you execute.

### Injection status
```lua
print(_G.__BEKON_INJECTED)   -- true  (set immediately after inject)
print(_G.__BEKON_VERSION)    -- "1.0"
```

### File system
```lua
-- All paths are relative to %LOCALAPPDATA%\BekonExecutor\workspace\
readfile("config.txt")                    -- returns string or nil
writefile("config.txt", "hello")          -- creates or overwrites
appendfile("log.txt", "new line\n")       -- adds to end
isfile("config.txt")                      -- bool
isfolder("myfolder")                      -- bool
makefolder("myfolder")                    -- creates directory
delfile("config.txt")                     -- deletes file
delfolder("myfolder")                     -- deletes folder
listfiles("myfolder")                     -- returns table of paths
```

### HTTP requests
```lua
local res = request({
    Url     = "https://pastebin.com/raw/XXXXXXXX",
    Method  = "GET",          -- "GET" | "POST" | "PUT" | "DELETE"
    Headers = {               -- optional
        ["Content-Type"] = "application/json",
        ["X-My-Header"]  = "value"
    },
    Body    = '{"key":"val"}' -- optional, string
})

print(res.StatusCode)         -- 200
print(res.Body)               -- response body string
print(res.Success)            -- bool
-- res.Headers = table of response headers
```

### Environment access
```lua
local genv = getgenv()        -- executor global environment table
local renv = getrenv()        -- Roblox global environment table
local fenv = getfenv(1)       -- current function environment
setfenv(1, newEnv)            -- set current function environment

-- Identity / thread level
getthreadidentity()           -- returns 7 (Level 7 = maximum)
setthreadidentity(7)          -- explicitly set (1-8)
getidentity()                 -- alias for getthreadidentity
setidentity(7)                -- alias for setthreadidentity
```

### Metatables
```lua
local mt = getrawmetatable(obj)        -- bypass __metatable lock
setreadonly(mt, false)                 -- unlock the metatable
mt.__index = function(t, k)            -- now you can modify it
    return rawget(t, k)
end
setreadonly(mt, true)                  -- lock it back
isreadonly(mt)                         -- bool
```

### Closures & hooks
```lua
-- Clone a function (same bytecode, independent upvalues)
local clone = clonefunction(someFunc)

-- Hook: replace orig with your fn, call orig inside yours
local origDmg = hookfunction(game.Workspace.SomeFunc, function(...)
    print("intercepted!")
    return origDmg(...)
end)
restorefunction(origDmg)       -- unhook

-- Wrap a Lua function as a C closure (bypasses some detections)
local wrapped = newcclosure(function(a, b) return a + b end)

isexecutorclosure(someFunc)    -- true if created by the executor
islclosure(someFunc)           -- true if it's a Lua closure
iscclosure(someFunc)           -- true if it's a C closure
checkcaller()                  -- true if called from executor context
```

### Upvalues
```lua
getupvalue(func, 1)            -- returns name, value of upvalue at index 1
setupvalue(func, 1, newVal)    -- overwrites upvalue 1
getupvalues(func)              -- returns table {name = value, ...}
```

### Bytecode / proto manipulation
```lua
-- Load and compile a string as Lua code
local fn, err = loadstring("return 1 + 1", "myChunk")
if fn then print(fn()) end     -- prints 2

-- Dump function to bytecode string
local bytes = dumpstring(myFunc)

-- Get/set constants inside a closure
getconstants(func)             -- table of all constants
getconstant(func, 1)           -- constant at index 1
setconstant(func, 1, "newval") -- overwrite constant 1

-- Sub-protos (nested functions inside a closure)
getprotos(func)                -- table of sub-function protos
getproto(func, 1)              -- sub-proto at index 1

-- Debug info
getinfo(func)                  -- table: name, what, source, linedefined, etc.
```

### Instance scanning
```lua
getinstances()                 -- all instances in the DataModel
getnilinstances()              -- instances parented to nil

-- Get the actual Lua function for a Script/LocalScript
getscriptclosure(script)       -- returns the Lua function or nil
getcallingscript()             -- Script instance running current thread

-- Signal connections
local conns = getconnections(part.Touched)
for _, c in ipairs(conns) do
    print(c.Function)          -- the connected callback
    -- c:Disconnect()          -- optionally disconnect
end
```

### Remote events / functions
```lua
-- Fire a RemoteEvent to the server (same as :FireServer())
fireremoteevent(game.ReplicatedStorage.MyEvent, arg1, arg2)

-- Invoke a RemoteFunction and get server return values
local result = invokeremotefunction(game.ReplicatedStorage.MyFunc, arg1)
```

### Drawing (2D screen overlay)
```lua
-- Create a circle on screen
local c = Drawing.new("Circle")
c.Position = Vector2.new(400, 300)
c.Radius   = 50
c.Color    = Color3.new(1, 0, 0)   -- red
c.Filled   = true
c.Visible  = true

-- Available types: "Circle" | "Square" | "Line" | "Triangle" | "Text" | "Image" | "Quad"

-- Text drawing
local t = Drawing.new("Text")
t.Text     = "Bekon"
t.Position = Vector2.new(100, 100)
t.Size     = 18
t.Color    = Color3.new(1, 1, 1)
t.Visible  = true

-- Remove all cached drawing objects
cleardrawcache()

-- Font IDs: Drawing.Fonts.UI | .System | .Plex | .Monospace
```

### Misc
```lua
-- Clipboard
setclipboard("copied text")
local text = getclipboard()

-- Console output (visible in DebugView / x64dbg)
printconsole("debug message")

-- Roblox FFlags (client-side feature flags)
setfflag("FFlagMyFlag", "True")

-- Executor info
local name, ver = identifyexecutor()   -- "BekonExecutor", "1.0"
getexecutorname()                      -- "BekonExecutor"

-- Syn/KRNL compatibility aliases
syn_request(opts)      -- same as request()
KRNL_request(opts)     -- same as request()
http_request(opts)     -- same as request()
```

---

## Updating signatures after Roblox patches

After each Roblox update, `ResolveAPI()` in `dllmain.cpp` may fail because offsets shifted.

**How to rescan:**
1. Open **x64dbg** → attach to `RobloxPlayerBeta.exe`
2. Go to **Memory Map** → find the main module's `.text` section
3. Right-click → **Find Pattern** → paste the byte pattern from `ResolveAPI()`
4. The new address is `found_address - module_base`
5. Update the offset in `dllmain.cpp` → rebuild `heart.dll` → push to GitHub Release

---

## Default credentials

| User | Pass |
|------|------|
| bekon | 123 |
| Montan | 321 |

Change in `executor\src\Auth.h` — edit the `Xor("...")` strings and rebuild.
