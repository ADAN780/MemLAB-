FROM node:20-bookworm

# Tools to build the C++ core
RUN apt-get update \
    && apt-get install -y g++ make nlohmann-json3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

# Build the C++ core inside the image
COPY core ./core
RUN make -C core

# Install backend packages
COPY backend/package.json ./backend/package.json
RUN cd backend && npm install --omit=dev

# Copy the rest of the backend (server.js and public/)
COPY backend ./backend

WORKDIR /app/backend
EXPOSE 3000
CMD ["node", "server.js"]
