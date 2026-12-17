FROM node:24-bookworm-slim
WORKDIR /app
COPY checks.mjs history.mjs page.mjs server.mjs style.css ./
RUN install -d -o node -g node /data
USER node
CMD ["node", "server.mjs"]
