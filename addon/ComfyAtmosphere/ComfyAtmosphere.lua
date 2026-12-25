-- The game's round blob under every unit is off while comfyatmos.dll draws real shadows. Put back at logout, so
-- the client's own config is left as it was.
local f = CreateFrame("Frame")
f:RegisterEvent("PLAYER_ENTERING_WORLD")
f:RegisterEvent("PLAYER_LOGOUT")
f:SetScript("OnEvent", function()
    if event == "PLAYER_ENTERING_WORLD" then
        SetCVar("shadowLOD", "0")
    else
        SetCVar("shadowLOD", GetCVarDefault("shadowLOD"))
    end
end)
