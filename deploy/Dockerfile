FROM python:3.12-slim
WORKDIR /app
COPY relay/ /app/relay/
RUN pip install --no-cache-dir "/app/relay[all]"
ENV TDECK_AGENTS_CONFIG=/config/config.yaml
VOLUME ["/config", "/data"]
EXPOSE 8790
CMD ["tdeck-agents", "run"]
