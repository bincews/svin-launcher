# Microsoft account setup

Svin supports switching between saved Microsoft and local profiles. The distributed build requires an approved application ID for Microsoft sign-in.

## Register an application

1. Register an application in your [Microsoft Entra tenant](https://entra.microsoft.com/), allowing personal Microsoft accounts. Copy its Application (client) ID.
2. Under Authentication, configure a mobile and desktop application with the redirect URI `http://localhost`. Enable public client flows to support device-code sign-in.
3. Submit the application ID for [Minecraft Game Service API review](https://aka.ms/mce-reviewappid).
4. After approval, enter the ID under **Settings → Services → Svin Microsoft application ID**. For a build with a built-in ID, set `-DSVIN_MSA_CLIENT_ID=<approved GUID>` in CMake.
5. Add a Microsoft account from the account menu and complete sign-in in your browser.

Microsoft profiles use the official Minecraft identity and skin services. Local profiles use Ely.by and automatically allow LAN connections without session verification.

Further reading: [Microsoft application registration](https://learn.microsoft.com/en-us/entra/identity-platform/quickstart-register-app) and [Minecraft API review](https://help.minecraft.net/hc/en-us/articles/16254801392141).
