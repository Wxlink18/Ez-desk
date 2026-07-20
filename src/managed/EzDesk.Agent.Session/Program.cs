namespace EzDesk.Agent.Session;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        try
        {
            var arguments = WorkerArguments.Parse(args);
            using var context = new WorkerApplicationContext(arguments);
            Application.Run(context);
        }
        catch (Exception error)
        {
            MessageBox.Show(
                $"EzDesk 会话进程启动失败：{error.Message}",
                "EzDesk Agent",
                MessageBoxButtons.OK,
                MessageBoxIcon.Error);
            Environment.ExitCode = 1;
        }
    }
}
