// Program.cs: Windows UI entry point; hardware remains closed on launch.
// Author: binbina <qingbinjia@qq.com>

namespace UfmBoot.Desktop;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        using var window = new BootWindow();
        if (args.Length == 1 && args[0] == "--smoke")
        {
            window.CreateControl();
            window.PerformLayout();
            Environment.ExitCode = window.CheckOfflineUi();
            return;
        }
        Application.Run(window);
    }
}
