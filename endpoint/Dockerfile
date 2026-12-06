FROM python:slim


ENV TERM xterm
WORKDIR /app

RUN apt-get update && apt-get install -y curl nano iproute2 git cron
# Build from this repository, including the fall monitor.
COPY . /app/endpoint
# Configure python
RUN pip install --upgrade pip
RUN pip install --no-cache-dir -r endpoint/requirements.txt
WORKDIR /app/endpoint
CMD ["python", "-u", "mh_endpoint.py"]
