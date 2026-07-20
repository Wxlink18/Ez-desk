FROM mcr.microsoft.com/dotnet/sdk:10.0-alpine AS build
WORKDIR /src
COPY ["src/server/EzDesk.ControlPlane/EzDesk.ControlPlane.csproj", "src/server/EzDesk.ControlPlane/"]
RUN dotnet restore "src/server/EzDesk.ControlPlane/EzDesk.ControlPlane.csproj"
COPY . .
RUN dotnet publish "src/server/EzDesk.ControlPlane/EzDesk.ControlPlane.csproj" \
    --configuration Release --no-restore --output /app/publish /p:UseAppHost=false

FROM mcr.microsoft.com/dotnet/aspnet:10.0-alpine AS runtime
WORKDIR /app
COPY --from=build /app/publish .
ENV ASPNETCORE_URLS=http://+:8080
EXPOSE 8080
USER $APP_UID
ENTRYPOINT ["dotnet", "EzDesk.ControlPlane.dll"]
