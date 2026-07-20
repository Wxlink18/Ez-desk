namespace EzDesk.Client.Core.Native;

public sealed class NativeRuntimeException : Exception
{
    public NativeRuntimeException(string message)
        : base(message)
    {
    }

    public NativeRuntimeException(string message, Exception innerException)
        : base(message, innerException)
    {
    }
}

